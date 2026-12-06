// BLE service for the phone app (spec/protocol.md section 2).
// NimBLE callbacks only queue the bytes; everything is handled in ble::loop() on the main task, so
// file systems, settings and the display are never touched from the BLE task.
#include "ble.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <SD_MMC.h>
#include <esp_ota_ops.h>
#include <esp_rom_crc.h>
#include <mbedtls/sha256.h>
#include "apps.h"
#include "channels_gen.h"
#include "config.h"
#include "gps.h"
#include "logger.h"
#include "net.h"
#include "proto.h"
#include "settings.h"
#include "values.h"

using proto::get16;
using proto::get32;
using proto::put32;

namespace ble {
void (*onSettingsChanged)(const char* key) = nullptr;
void (*onEvent)(const uint8_t* p, int n) = nullptr;

namespace {
const char* SVC = "6b1a0001-2b5e-4a46-9d1c-1f5d4c8a0000";
const char* C_INFO = "6b1a0002-2b5e-4a46-9d1c-1f5d4c8a0000";
const char* C_LIVE = "6b1a0003-2b5e-4a46-9d1c-1f5d4c8a0000";
const char* C_CMD = "6b1a0004-2b5e-4a46-9d1c-1f5d4c8a0000";
const char* C_BULK = "6b1a0005-2b5e-4a46-9d1c-1f5d4c8a0000";

enum Op : uint8_t {
  OP_INFO = 1, OP_LIST, OP_READ, OP_WRITE_BEGIN, OP_WRITE_END, OP_DELETE, OP_GET, OP_SET, OP_LIVE,
  OP_OTA_BEGIN, OP_OTA_END, OP_REBOOT, OP_RELAY, OP_PAIR, OP_EVENT
};
enum Status : uint8_t { ST_OK = 0, ST_UNKNOWN, ST_BAD_ARGS, ST_NOT_FOUND, ST_BUSY, ST_IO, ST_VERIFY };

struct Msg { bool bulk; uint16_t len; uint8_t d[514]; };
QueueHandle_t q = nullptr;

NimBLEServer* server = nullptr;
NimBLECharacteristic *chInfo, *chLive, *chCmd, *chBulk;
volatile bool connected = false;
volatile uint16_t mtu = 23;

// live
uint16_t liveCh[64];
int liveN = 0;
uint32_t liveEvery = 0, liveAt = 0;

// read (download)
File rdFile;
uint32_t rdOff = 0, rdEnd = 0, rdCrc = 0;
uint8_t rdReq = 0;

// write (upload) - to a file, a relay temp file, or the OTA partition
enum class Wr { None, File, Relay, Ota } wr = Wr::None;
File wrFile;
char wrPath[64];
uint32_t wrSize = 0, wrGot = 0, wrCrc = 0, wrCrcWant = 0, wrAckAt = 0, relayTarget = 0;
esp_ota_handle_t ota = 0;
const esp_partition_t* otaPart = nullptr;
mbedtls_sha256_context sha;
uint8_t shaWant[32];
uint32_t rebootAt = 0;

class ServerCb : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo&) override { connected = true; }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override {
    connected = false;
    mtu = 23;
    NimBLEDevice::startAdvertising();
  }
  void onMTUChange(uint16_t m, NimBLEConnInfo&) override { mtu = m; }
};

class WriteCb : public NimBLECharacteristicCallbacks {
 public:
  explicit WriteCb(bool b) : bulk(b) {}
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo&) override {
    NimBLEAttValue v = c->getValue();
    Msg m;
    m.bulk = bulk;
    m.len = (uint16_t)std::min((size_t)sizeof m.d, (size_t)v.size());
    memcpy(m.d, v.data(), m.len);
    xQueueSend(q, &m, pdMS_TO_TICKS(20));   // brief wait: flow control keeps the app within the queue
  }
  bool bulk;
};

fs::FS* fsFor(const char* path) {
  if (!path || path[0] != '/' || strstr(path, "..")) return nullptr;
  if (!strncmp(path, "/logs", 5)) return logger::cardOk() ? (fs::FS*)&SD_MMC : nullptr;
  if (!strncmp(path, "/cfg", 4)) return &LittleFS;
  return nullptr;
}

void respond(uint8_t op, uint8_t req, uint8_t status, const uint8_t* p = nullptr, size_t n = 0) {
  static uint8_t b[520];
  b[0] = op | 0x80;
  b[1] = req;
  b[2] = status;
  n = min(n, sizeof b - 3);
  if (n) memcpy(b + 3, p, n);
  chCmd->setValue(b, 3 + n);
  chCmd->notify();
}
void respondJson(uint8_t op, uint8_t req, const JsonDocument& doc) {
  char s[512];
  size_t n = serializeJson(doc, s, sizeof s);
  respond(op, req, ST_OK, (const uint8_t*)s, n);
}

void infoJson(JsonDocument& d) {
  char id[8], nw[10];
  snprintf(id, sizeof id, "%06lX", (unsigned long)net::myId());
  snprintf(nw, sizeof nw, "%08lX", (unsigned long)net::networkId());
  d["kind"] = "gauge";
  d["id"] = id;
  d["fw"] = FW_VERSION_STR;
  d["board"] = BOARD_NAME;
  JsonArray c = d["caps"].to<JsonArray>();
  if (gps::present()) c.add("gps");
  if (logger::cardOk()) c.add("sd");
  c.add("imu");
  d["network"] = nw;
  d["role"] = net::isLeader() ? "leader" : "follower";
  d["name"] = settings::get().name;
}

void updateInfoChar() {
  JsonDocument d;
  infoJson(d);
  char s[400];
  size_t n = serializeJson(d, s, sizeof s);
  chInfo->setValue((uint8_t*)s, n);
}

void otaAbort() {
  if (ota) esp_ota_abort(ota);
  ota = 0;
  mbedtls_sha256_free(&sha);
}

void endWrite() {
  if (wrFile) wrFile.close();
  if (wr == Wr::Ota) otaAbort();
  wr = Wr::None;
}

void handleCmd(const uint8_t* d, int n) {
  if (n < 2) return;
  uint8_t op = d[0], req = d[1];
  const uint8_t* p = d + 2;
  int pn = n - 2;
  char path[64];
  auto str = [&](const uint8_t* s, int len) {
    len = constrain(len, 0, (int)sizeof path - 1);
    memcpy(path, s, len);
    path[len] = 0;
    return path;
  };

  switch (op) {
    case OP_INFO: {
      JsonDocument doc;
      infoJson(doc);
      respondJson(op, req, doc);
      break;
    }
    case OP_LIST: {
      str(p, pn);
      fs::FS* fs = fsFor(path);
      File dir = fs ? fs->open(path) : File();
      if (!dir || !dir.isDirectory()) {
        respond(op, req, ST_NOT_FOUND);
        break;
      }
      JsonDocument doc;
      JsonArray a = doc.to<JsonArray>();
      for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
        JsonObject o = a.add<JsonObject>();
        o["n"] = f.name();
        o["s"] = f.size();
        o["t"] = (uint32_t)f.getLastWrite();
        if (measureJson(doc) > 470) break;   // one response; the app pages logs by deleting/renaming (TODO paging)
      }
      respondJson(op, req, doc);
      break;
    }
    case OP_READ: {
      if (pn < 9) return respond(op, req, ST_BAD_ARGS);
      uint32_t off = get32(p), len = get32(p + 4);
      str(p + 8, pn - 8);
      fs::FS* fs = fsFor(path);
      if (rdFile) rdFile.close();
      rdFile = fs ? fs->open(path, "r") : File();
      if (!rdFile) return respond(op, req, ST_NOT_FOUND);
      rdOff = min(off, (uint32_t)rdFile.size());
      rdEnd = min((uint64_t)rdOff + len, (uint64_t)rdFile.size());
      rdCrc = 0;
      rdReq = req;
      rdFile.seek(rdOff);
      break;   // streamed from loop(); response sent at the end
    }
    case OP_WRITE_BEGIN:
    case OP_RELAY: {
      int o = 0;
      if (op == OP_RELAY) {
        if (pn < 3) return respond(op, req, ST_BAD_ARGS);
        relayTarget = (p[0] << 16) | (p[1] << 8) | p[2];
        o = 3;
      }
      if (pn - o < 9) return respond(op, req, ST_BAD_ARGS);
      endWrite();
      wrSize = get32(p + o);
      wrCrcWant = get32(p + o + 4);
      strlcpy(wrPath, str(p + o + 8, pn - o - 8), sizeof wrPath);
      if (strncmp(wrPath, "/cfg/", 5) != 0 || strstr(wrPath, "..")) return respond(op, req, ST_BAD_ARGS);
      wrFile = LittleFS.open(op == OP_RELAY ? "/cfg/.relay" : "/cfg/.upload", "w");
      if (!wrFile) return respond(op, req, ST_IO);
      wr = op == OP_RELAY ? Wr::Relay : Wr::File;
      wrGot = wrCrc = wrAckAt = 0;
      respond(op, req, ST_OK);
      break;
    }
    case OP_WRITE_END: {
      if (wr != Wr::File && wr != Wr::Relay) return respond(op, req, ST_BAD_ARGS);
      wrFile.close();
      bool ok = wrGot == wrSize && wrCrc == wrCrcWant;
      Wr kind = wr;
      wr = Wr::None;
      if (!ok) {
        LittleFS.remove(kind == Wr::Relay ? "/cfg/.relay" : "/cfg/.upload");
        return respond(op, req, ST_VERIFY);
      }
      if (kind == Wr::Relay) {
        respond(op, req, net::relayStart(relayTarget, "/cfg/.relay", wrPath) ? ST_OK : ST_BUSY);
      } else {
        LittleFS.remove(wrPath);
        LittleFS.rename("/cfg/.upload", wrPath);
        respond(op, req, ST_OK);
        if (onSettingsChanged) onSettingsChanged(wrPath);   // a screen file may have changed
      }
      break;
    }
    case OP_DELETE: {
      str(p, pn);
      fs::FS* fs = fsFor(path);
      respond(op, req, fs && fs->remove(path) ? ST_OK : ST_NOT_FOUND);
      break;
    }
    case OP_GET: {
      str(p, pn);
      JsonDocument doc;
      if (!strcmp(path, "relay")) doc.set(net::relayProgress());
      else settings::getKey(path, doc);
      if (doc.isNull()) return respond(op, req, ST_NOT_FOUND);
      respondJson(op, req, doc);
      break;
    }
    case OP_SET: {
      const uint8_t* z = (const uint8_t*)memchr(p, 0, pn);
      if (!z) return respond(op, req, ST_BAD_ARGS);
      str(p, z - p);
      JsonDocument doc;
      if (deserializeJson(doc, (const char*)z + 1, pn - (z - p) - 1)) return respond(op, req, ST_BAD_ARGS);
      if (!settings::setKey(path, doc.as<JsonVariantConst>())) return respond(op, req, ST_BAD_ARGS);
      settings::save();
      updateInfoChar();
      respond(op, req, ST_OK);
      if (onSettingsChanged) onSettingsChanged(path);
      break;
    }
    case OP_LIVE: {
      if (pn < 2) return respond(op, req, ST_BAD_ARGS);
      liveN = min((int)p[1], min(64, (pn - 2) / 2));
      for (int i = 0; i < liveN; i++) liveCh[i] = get16(p + 2 + i * 2);
      liveEvery = p[0] ? 1000 / p[0] : 100;
      respond(op, req, ST_OK);
      break;
    }
    case OP_OTA_BEGIN: {
      if (pn < 36) return respond(op, req, ST_BAD_ARGS);
      endWrite();
      wrSize = get32(p);
      memcpy(shaWant, p + 4, 32);
      otaPart = esp_ota_get_next_update_partition(nullptr);
      if (!otaPart || wrSize > otaPart->size) return respond(op, req, ST_BAD_ARGS);
      if (esp_ota_begin(otaPart, wrSize, &ota) != ESP_OK) return respond(op, req, ST_IO);
      mbedtls_sha256_init(&sha);
      mbedtls_sha256_starts(&sha, 0);
      wr = Wr::Ota;
      wrGot = wrAckAt = 0;
      respond(op, req, ST_OK);
      break;
    }
    case OP_OTA_END: {
      if (wr != Wr::Ota) return respond(op, req, ST_BAD_ARGS);
      uint8_t got[32];
      mbedtls_sha256_finish(&sha, got);
      mbedtls_sha256_free(&sha);
      wr = Wr::None;
      if (wrGot != wrSize || memcmp(got, shaWant, 32) != 0) {
        esp_ota_abort(ota);
        ota = 0;
        return respond(op, req, ST_VERIFY);
      }
      esp_err_t e = esp_ota_end(ota);
      ota = 0;
      if (e != ESP_OK || esp_ota_set_boot_partition(otaPart) != ESP_OK) return respond(op, req, ST_IO);
      // remember where we came from, so a bad image rolls back (see guardBoot)
      Preferences pr;
      pr.begin("halo_ota", false);
      pr.putString("prev", esp_ota_get_running_partition()->label);
      pr.putUChar("tries", 1);
      pr.end();
      respond(op, req, ST_OK);
      rebootAt = millis() + 800;
      break;
    }
    case OP_REBOOT:
      respond(op, req, ST_OK);
      rebootAt = millis() + 300;
      break;
    case OP_PAIR:
      if (net::pairOffered()) {
        net::acceptPair();
        updateInfoChar();
        respond(op, req, ST_OK);
      } else {
        respond(op, req, ST_NOT_FOUND);
      }
      break;
    case OP_EVENT:
      if (pn < 1) return respond(op, req, ST_BAD_ARGS);
      net::sendEvent(p[0], p + 1, pn - 1);
      if (onEvent) onEvent(p, pn);
      respond(op, req, ST_OK);
      break;
    default: respond(op, req, ST_UNKNOWN);
  }
}

void handleBulk(const uint8_t* d, int n) {
  if (n < 4 || wr == Wr::None) return;
  uint32_t off = get32(d);
  const uint8_t* data = d + 4;
  int dn = n - 4;
  if (off != wrGot) return;   // the app resends from the last flow-control offset
  if (wr == Wr::Ota) {
    if (esp_ota_write(ota, data, dn) != ESP_OK) {
      otaAbort();
      wr = Wr::None;
      return;
    }
    mbedtls_sha256_update(&sha, data, dn);
  } else {
    if (wrFile.write(data, dn) != (size_t)dn) {
      endWrite();
      return;
    }
    wrCrc = esp_rom_crc32_le(wrCrc, data, dn);
  }
  wrGot += dn;
  if (wrGot - wrAckAt >= 16384 || wrGot == wrSize) {   // flow control
    wrAckAt = wrGot;
    uint8_t a[4];
    put32(a, wrGot);
    chBulk->setValue(a, 4);
    chBulk->notify();
  }
}

void pumpRead() {
  if (!rdFile || !connected) return;
  uint8_t b[512];
  int room = min((int)sizeof b, (int)mtu - 3) - 4;
  for (int k = 0; k < 4 && rdOff < rdEnd; k++) {   // a few chunks per loop keeps the display running
    int n = rdFile.read(b + 4, min((uint32_t)room, rdEnd - rdOff));
    if (n <= 0) break;
    put32(b, rdOff);
    chBulk->setValue(b, 4 + n);
    if (!chBulk->notify()) {   // stack busy: rewind and retry next loop
      rdFile.seek(rdOff);
      return;
    }
    rdCrc = esp_rom_crc32_le(rdCrc, b + 4, n);
    rdOff += n;
  }
  if (rdOff >= rdEnd) {
    rdFile.close();
    uint8_t c[4];
    put32(c, rdCrc);
    respond(OP_READ, rdReq, ST_OK, c, 4);
  }
}

void pumpLive() {
  if (!liveN || !connected || millis() - liveAt < liveEvery) return;
  liveAt = millis();
  uint8_t b[1 + 6 * proto::MAX_DATA_VALUES];
  int n = 0;
  for (int i = 0; i < liveN && n < proto::MAX_DATA_VALUES; i++) {
    float v = values::get(liveCh[i]);
    proto::put16(b + 1 + n * 6, liveCh[i]);
    proto::putF(b + 3 + n * 6, v);
    n++;
  }
  b[0] = n;
  chLive->setValue(b, 1 + n * 6);
  chLive->notify();
}
}  // namespace

void guardBoot() {
  Preferences pr;
  pr.begin("halo_ota", false);
  uint8_t tries = pr.getUChar("tries", 0);
  if (tries) {
    if (tries > 3) {   // new image keeps failing: go back to the previous one
      String prev = pr.getString("prev", "");
      const esp_partition_t* p =
          esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, prev.c_str());
      pr.putUChar("tries", 0);
      pr.end();
      if (p) {
        esp_ota_set_boot_partition(p);
        esp_restart();
      }
      return;
    }
    pr.putUChar("tries", tries + 1);
  }
  pr.end();
}

void begin() {
  q = xQueueCreate(16, sizeof(Msg));
  char name[24];
  snprintf(name, sizeof name, "Halo-Gauge-%06lX", (unsigned long)net::myId());
  NimBLEDevice::init(name);
  NimBLEDevice::setMTU(517);
  server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerCb());
  NimBLEService* s = server->createService(SVC);
  chInfo = s->createCharacteristic(C_INFO, NIMBLE_PROPERTY::READ);
  chLive = s->createCharacteristic(C_LIVE, NIMBLE_PROPERTY::NOTIFY);
  chCmd = s->createCharacteristic(C_CMD, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::NOTIFY);
  chBulk = s->createCharacteristic(C_BULK, NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::NOTIFY);
  chCmd->setCallbacks(new WriteCb(false));
  chBulk->setCallbacks(new WriteCb(true));
  updateInfoChar();
  s->start();

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(SVC);
  uint8_t mfg[7] = {0xFF, 0xFF, proto::KIND_GAUGE};
  put32(mfg + 3, net::networkId());
  adv->setManufacturerData(mfg, sizeof mfg);
  adv->setName(name);
  adv->enableScanResponse(true);
  adv->start();
}

void loop() {
  static uint32_t lastNet = 0;
  if (net::networkId() != lastNet) {   // re-advertise with the new car id after pairing
    lastNet = net::networkId();
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    uint8_t mfg[7] = {0xFF, 0xFF, proto::KIND_GAUGE};
    put32(mfg + 3, lastNet);
    adv->stop();
    adv->setManufacturerData(mfg, sizeof mfg);
    adv->start();
    updateInfoChar();
  }
  Msg m;
  for (int i = 0; i < 8 && xQueueReceive(q, &m, 0) == pdTRUE; i++) {
    if (m.bulk) handleBulk(m.d, m.len);
    else handleCmd(m.d, m.len);
  }
  pumpRead();
  pumpLive();
  apps::bleConnected = connected;
  if (rebootAt && millis() > rebootAt) esp_restart();
  static bool marked = false;
  if (!marked && millis() > 60000) {   // a minute of normal running: the image is good
    marked = true;
    Preferences pr;
    pr.begin("halo_ota", false);
    if (pr.getUChar("tries", 0)) pr.putUChar("tries", 0);
    pr.end();
    esp_ota_mark_app_valid_cancel_rollback();
  }
}

bool isConnected() { return connected; }
}  // namespace ble
