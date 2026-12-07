#include "ble_svc.h"

#include <NimBLEDevice.h>
#include <freertos/queue.h>

#include "channels_gen.h"
#include "config.h"
#include "hub.h"
#include "hub_net.h"
#include "ota.h"
#include "settings.h"

using namespace halo;

namespace ble {
namespace {

const char* const kService = "6b1a0001-2b5e-4a46-9d1c-1f5d4c8a0000";
const char* const kInfo = "6b1a0002-2b5e-4a46-9d1c-1f5d4c8a0000";
const char* const kLive = "6b1a0003-2b5e-4a46-9d1c-1f5d4c8a0000";
const char* const kCmd = "6b1a0004-2b5e-4a46-9d1c-1f5d4c8a0000";
const char* const kBulk = "6b1a0005-2b5e-4a46-9d1c-1f5d4c8a0000";

enum Op : uint8_t {
  OP_INFO = 0x01, OP_LIST = 0x02, OP_READ = 0x03, OP_WRITE_BEGIN = 0x04, OP_WRITE_END = 0x05, OP_DELETE = 0x06,
  OP_GET = 0x07, OP_SET = 0x08, OP_LIVE = 0x09, OP_OTA_BEGIN = 0x0A, OP_OTA_END = 0x0B, OP_REBOOT = 0x0C,
  OP_RELAY = 0x0D, OP_PAIR = 0x0E, OP_EVENT = 0x0F,
};
enum Status : uint8_t { ST_OK = 0, ST_UNKNOWN_OP = 1, ST_BAD_ARGS = 2, ST_NOT_FOUND = 3, ST_BUSY = 4, ST_IO = 5, ST_VERIFY = 6 };

struct Msg {
  uint16_t len;
  uint8_t d[516];
};

NimBLEServer* gServer = nullptr;
NimBLECharacteristic* gInfoChr = nullptr;
NimBLECharacteristic* gLiveChr = nullptr;
NimBLECharacteristic* gCmdChr = nullptr;
NimBLECharacteristic* gBulkChr = nullptr;
QueueHandle_t gCmdQ = nullptr, gBulkQ = nullptr;
volatile bool gConnected = false;
volatile bool gDisconnected = false;    // set in the BLE task, handled in loop()
volatile bool gBulkOverflow = false;
uint16_t gMtu = 23;

Msg gBulkMsg;                           // loop-side buffer for bulk chunks

uint16_t gLiveCh[64];                   // what the app asked for, derived channels expanded
int gLiveN = 0;

uint32_t gAckedAt = 0;                  // OTA flow control: offset last notified on bulk
uint32_t gResyncAt = 0;
uint32_t gRebootAt = 0;

uint16_t maxPayload() { return gMtu > 3 ? gMtu - 3 : 20; }

void notifyBulkOffset(uint32_t off) {
  uint8_t b[4];
  proto::put32(b, off);
  gBulkChr->setValue(b, 4);
  gBulkChr->notify();
}

void respond(uint8_t op, uint8_t req, uint8_t status, const uint8_t* payload = nullptr, size_t n = 0) {
  static uint8_t b[520];
  size_t cap = maxPayload() < sizeof(b) ? maxPayload() : sizeof(b);
  if (3 + n > cap) n = cap - 3;          // protocol has no fragmentation for cmd responses
  b[0] = op | 0x80;
  b[1] = req;
  b[2] = status;
  if (n) memcpy(b + 3, payload, n);
  gCmdChr->setValue(b, 3 + n);
  gCmdChr->notify();
}

void respondStr(uint8_t op, uint8_t req, uint8_t status, const String& s) {
  respond(op, req, status, (const uint8_t*)s.c_str(), s.length());
}

void addLive(uint16_t ch) {
  for (int i = 0; i < gLiveN; i++)
    if (gLiveCh[i] == ch) return;
  if (gLiveN < (int)(sizeof(gLiveCh) / sizeof(gLiveCh[0]))) gLiveCh[gLiveN++] = ch;
}

void handleBulk(const uint8_t* d, size_t n);

void drainBulk(int max) {
  for (int i = 0; i < max && gBulkQ && xQueueReceive(gBulkQ, &gBulkMsg, 0) == pdTRUE; i++) handleBulk(gBulkMsg.d, gBulkMsg.len);
}

void handleCmd(const uint8_t* d, size_t n) {
  if (n < 2) return;
  uint8_t op = d[0], req = d[1];
  const uint8_t* p = d + 2;
  size_t pn = n - 2;
  switch (op) {
    case OP_INFO:
      respondStr(op, req, ST_OK, hub::infoJson());
      break;
    case OP_GET: {
      String key((const char*)p, pn), out;
      uint8_t st = settings::getJson(key.c_str(), out);
      respondStr(op, req, st, st == ST_OK ? out : String());
      break;
    }
    case OP_SET: {
      const uint8_t* z = (const uint8_t*)memchr(p, 0, pn);
      if (!z) {
        respond(op, req, ST_BAD_ARGS);
        break;
      }
      String key((const char*)p, z - p);
      uint8_t st = settings::setJson(key.c_str(), (const char*)z + 1, pn - (z - p) - 1);
      respond(op, req, st);
      if (st == ST_OK) hub::settingsChanged();
      break;
    }
    case OP_LIVE: {
      if (pn < 2 || pn < 2 + p[1] * 2u) {
        respond(op, req, ST_BAD_ARGS);
        break;
      }
      uint16_t ch[64];
      int cnt = p[1] > 64 ? 64 : p[1];
      gLiveN = 0;
      for (int i = 0; i < cnt; i++) {
        ch[i] = proto::get16(p + 2 + i * 2);
        if (const DerivedChannel* dc = derivedById(ch[i]))
          for (int k = 0; k < dc->count; k++) addLive(dc->sources[k]);
        else addLive(ch[i]);
      }
      hub::setLive(p[0], ch, cnt);
      respond(op, req, ST_OK);
      break;
    }
    case OP_OTA_BEGIN: {
      if (pn < 36) {
        respond(op, req, ST_BAD_ARGS);
        break;
      }
      xQueueReset(gBulkQ);
      gBulkOverflow = false;
      uint8_t st = ota::begin(proto::get32(p), p + 4);
      gAckedAt = 0;
      respond(op, req, st);
      if (st == ST_OK) Serial.printf("# OTA started, %lu bytes\n", (unsigned long)ota::size());
      break;
    }
    case OP_OTA_END: {
      drainBulk(1000);                  // chunks written before OTA_END are all queued by now
      uint8_t st = ota::end();
      respond(op, req, st);
      Serial.printf("# OTA end: %s\n", st == ST_OK ? "ok, rebooting" : st == ST_VERIFY ? "verify failed" : "error");
      if (st == ST_OK) gRebootAt = millis() + 500;
      break;
    }
    case OP_REBOOT:
      respond(op, req, ST_OK);
      gRebootAt = millis() + 300;
      break;
    case OP_PAIR:
      if (pn < 1) {
        respond(op, req, ST_BAD_ARGS);
        break;
      }
      net::openPairing(p[0]);
      respond(op, req, ST_OK);
      break;
    case OP_EVENT: {
      proto::Event e;
      if (!proto::decodeEvent(p, pn, e)) {
        respond(op, req, ST_BAD_ARGS);
        break;
      }
      hub::sendEvent(e);
      respond(op, req, ST_OK);
      break;
    }
    default:                            // LIST/READ/WRITE_*/DELETE/RELAY: the hub has no files
      respond(op, req, ST_UNKNOWN_OP);
      break;
  }
}

void handleBulk(const uint8_t* d, size_t n) {
  if (n < 4 || !ota::active()) return;
  uint32_t off = proto::get32(d);
  if (!ota::write(off, d + 4, n - 4)) {
    // out of order (a chunk was lost): tell the app where to resume, at most every 200 ms
    if (ota::active() && millis() - gResyncAt > 200) {
      gResyncAt = millis();
      notifyBulkOffset(ota::received());
    }
    return;
  }
  uint32_t got = ota::received();
  if (got - gAckedAt >= OTA_FLOW_CONTROL_BYTES || got == ota::size()) {
    gAckedAt = got;
    notifyBulkOffset(got);
  }
}

// ---- NimBLE callbacks (run in the BLE host task: only copy data out) ----
class ServerCb : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo& info) override {
    gConnected = true;
    gMtu = info.getMTU();
  }
  void onDisconnect(NimBLEServer* s, NimBLEConnInfo&, int) override {
    gConnected = s->getConnectedCount() > 0;
    gDisconnected = true;
  }
  void onMTUChange(uint16_t mtu, NimBLEConnInfo&) override { gMtu = mtu; }
} gServerCb;

class InfoCb : public NimBLECharacteristicCallbacks {
  void onRead(NimBLECharacteristic* c, NimBLEConnInfo&) override { c->setValue(hub::infoJson().c_str()); }
} gInfoCb;

class QueueCb : public NimBLECharacteristicCallbacks {
 public:
  explicit QueueCb(QueueHandle_t* q, bool bulk) : q_(q), bulk_(bulk) {}
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo&) override {
    NimBLEAttValue v = c->getValue();
    static Msg m;                       // one writer at a time (BLE host task)
    m.len = v.size() > sizeof(m.d) ? sizeof(m.d) : v.size();
    memcpy(m.d, v.data(), m.len);
    if (xQueueSend(*q_, &m, 0) != pdTRUE && bulk_) gBulkOverflow = true;
  }

 private:
  QueueHandle_t* q_;
  bool bulk_;
};
QueueCb gCmdCb(&gCmdQ, false);
QueueCb gBulkCb(&gBulkQ, true);

}  // namespace

void begin(uint32_t id, uint32_t network) {
  gCmdQ = xQueueCreate(8, sizeof(Msg));
  // 32 KB may be in flight (protocol.md): ~66 chunks of 506 bytes at MTU 517
  gBulkQ = xQueueCreate(72, sizeof(Msg));
  char name[24];
  snprintf(name, sizeof name, "Halo-Hub-%06lX", (unsigned long)id);
  NimBLEDevice::init(name);
  NimBLEDevice::setMTU(517);
  gServer = NimBLEDevice::createServer();
  gServer->setCallbacks(&gServerCb);
  gServer->advertiseOnDisconnect(true);
  NimBLEService* svc = gServer->createService(kService);
  gInfoChr = svc->createCharacteristic(kInfo, NIMBLE_PROPERTY::READ);
  gInfoChr->setCallbacks(&gInfoCb);
  gLiveChr = svc->createCharacteristic(kLive, NIMBLE_PROPERTY::NOTIFY);
  gCmdChr = svc->createCharacteristic(kCmd, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::NOTIFY);
  gCmdChr->setCallbacks(&gCmdCb);
  gBulkChr = svc->createCharacteristic(kBulk, NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::NOTIFY);
  gBulkChr->setCallbacks(&gBulkCb);
  svc->start();

  NimBLEAdvertisementData ad, sr;
  ad.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
  ad.addServiceUUID(NimBLEUUID(kService));
  sr.setName(name);
  uint8_t mfg[7] = {0xFF, 0xFF, proto::KIND_HUB, 0, 0, 0, 0};   // test company id, kind, network id
  proto::put32(mfg + 3, network);
  sr.setManufacturerData(mfg, sizeof mfg);
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->setAdvertisementData(ad);
  adv->setScanResponseData(sr);
  adv->enableScanResponse(true);
  adv->start();
  Serial.printf("# BLE advertising as %s\n", name);
}

void loop() {
  if (gDisconnected) {
    gDisconnected = false;
    if (!gConnected) {
      gLiveN = 0;
      hub::setLive(0, nullptr, 0);
      if (ota::active()) {
        ota::abort();
        Serial.println("# OTA aborted (app disconnected)");
      }
    }
  }
  static Msg m;
  drainBulk(16);
  if (gBulkOverflow && ota::active()) {
    gBulkOverflow = false;
    notifyBulkOffset(ota::received());
  }
  if (gCmdQ && xQueueReceive(gCmdQ, &m, 0) == pdTRUE) handleCmd(m.d, m.len);
  if (gRebootAt && (int32_t)(millis() - gRebootAt) >= 0) {
    Serial.println("# rebooting");
    Serial.flush();
    ESP.restart();
  }
}

bool connected() { return gConnected; }

void sendLive(const proto::Value* v, size_t n) {
  if (!gConnected || gLiveN == 0) return;
  proto::Value sel[proto::MAX_DATA_VALUES];
  size_t k = 0;
  for (size_t i = 0; i < n && k < proto::MAX_DATA_VALUES; i++)
    for (int j = 0; j < gLiveN; j++)
      if (gLiveCh[j] == v[i].channel) {
        sel[k++] = v[i];
        break;
      }
  if (!k) return;
  uint8_t b[proto::MAX_PACKET];
  size_t cap = maxPayload() < sizeof(b) ? maxPayload() : sizeof(b);
  size_t len = proto::encodeDataPayload(b, cap, sel, k);
  gLiveChr->setValue(b, len);
  gLiveChr->notify();
}

}  // namespace ble
