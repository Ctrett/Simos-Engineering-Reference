// BLE client for Switchleg1/bri3d esp32-isotp-ble-bridge (Macchina A0).
//
// Protocol (from the bridge source, main/ble_server.* and isotp_bridge.c):
//   service 0xABF0, write requests to 0xABF1, replies notify on 0xABF2.
//   Every message = 8-byte header + payload, little-endian:
//     [0] 0xF1  [1] flags  [2..3] rxID  [4..5] txID  [6..7] payload size
//   SimosTools sends rxID=0x7E8, txID=0x7E0 for the engine ECU.
//   Messages larger than the BLE MTU are split: the first chunk keeps the
//   header with flag 0x08 set, the rest are [0xF2][chunk#][data...].
//   One notification can carry several header+payload messages back to back.
#include "a0_bridge.h"
#include "config.h"
#if SOURCE_A0_BLE

#include <NimBLEDevice.h>
#include <freertos/queue.h>

namespace a0 {
namespace {

const NimBLEUUID kService((uint16_t)0xABF0);
const NimBLEUUID kDataWrite((uint16_t)0xABF1);
const NimBLEUUID kDataNotify((uint16_t)0xABF2);

constexpr uint8_t kHeaderId = 0xF1;
constexpr uint8_t kPartialId = 0xF2;
constexpr uint8_t kFlagSplit = 0x08;
constexpr uint8_t kFlagSettings = 0x80;
constexpr uint16_t kEcuRx = 0x7E8;
constexpr uint16_t kEcuTx = 0x7E0;

volatile State gState = State::Idle;
String gNameFilter;
String gDeviceName;
NimBLEAddress gFoundAddr;
volatile bool gFound = false;
uint32_t gNextAttemptMs = 0;

NimBLEClient* gClient = nullptr;
NimBLERemoteCharacteristic* gWrite = nullptr;
QueueHandle_t gRxQueue = nullptr;

// split-packet reassembly (runs in the NimBLE host task)
uint8_t gSplitBuf[1024];
size_t gSplitLen = 0, gSplitNeed = 0;
uint8_t gSplitFlags = 0, gSplitChunk = 0;
bool gSplitActive = false;

void deliver(uint8_t flags, const uint8_t* p, size_t n) {
  if (flags & kFlagSettings) return;          // bridge settings echo, not ECU data
  if (n == 0 || n > sizeof(Response::data)) return;
  Response r;
  r.len = n;
  memcpy(r.data, p, n);
  xQueueSend(gRxQueue, &r, 0);
}

void parseMessages(const uint8_t* p, size_t n) {
  while (n >= 8) {
    if (p[0] != kHeaderId) return;
    uint8_t flags = p[1];
    uint16_t size = p[6] | (p[7] << 8);
    if (size > n - 8) {
      if ((flags & kFlagSplit) && size <= sizeof(gSplitBuf)) {
        gSplitLen = n - 8;
        memcpy(gSplitBuf, p + 8, gSplitLen);
        gSplitNeed = size;
        gSplitFlags = flags & ~kFlagSplit;
        gSplitChunk = 1;
        gSplitActive = true;
      }
      return;
    }
    deliver(flags, p + 8, size);
    p += 8 + size;
    n -= 8 + size;
  }
}

void onNotify(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
  if (gSplitActive && len >= 2 && data[0] == kPartialId) {
    if (data[1] != gSplitChunk || gSplitLen + len - 2 > sizeof(gSplitBuf)) {
      gSplitActive = false;
      return;
    }
    memcpy(gSplitBuf + gSplitLen, data + 2, len - 2);
    gSplitLen += len - 2;
    gSplitChunk++;
    if (gSplitLen >= gSplitNeed) {
      gSplitActive = false;
      deliver(gSplitFlags, gSplitBuf, gSplitNeed);
    }
    return;
  }
  gSplitActive = false;
  parseMessages(data, len);
}

class ScanCallbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* dev) override {
    if (gFound || !dev->isAdvertisingService(kService)) return;
    if (gNameFilter.length() && gNameFilter != dev->getName().c_str()) return;
    gFoundAddr = dev->getAddress();
    gDeviceName = dev->getName().c_str();
    gFound = true;   // loop() stops the scan and connects
  }
  void onScanEnd(const NimBLEScanResults&, int) override {
    if (gState == State::Scanning && !gFound) {
      gState = State::Idle;
      gNextAttemptMs = millis() + 500;
    }
  }
} gScanCallbacks;

class ClientCallbacks : public NimBLEClientCallbacks {
  void onDisconnect(NimBLEClient*, int reason) override {
    Serial.printf("[a0] disconnected (reason %d)\n", reason);
    gWrite = nullptr;
    gState = State::Idle;
    gNextAttemptMs = millis() + 2000;
  }
} gClientCallbacks;

bool connectFound() {
  if (!gClient) {
    gClient = NimBLEDevice::createClient();
    gClient->setClientCallbacks(&gClientCallbacks, false);
    gClient->setConnectTimeout(5000);
  }
  if (!gClient->connect(gFoundAddr)) {
    Serial.println("[a0] connect failed");
    return false;
  }
  NimBLERemoteService* svc = gClient->getService(kService);
  NimBLERemoteCharacteristic* notify = svc ? svc->getCharacteristic(kDataNotify) : nullptr;
  gWrite = svc ? svc->getCharacteristic(kDataWrite) : nullptr;
  if (!gWrite || !notify || !notify->subscribe(true, onNotify)) {
    Serial.println("[a0] bridge service/characteristics not found");
    gWrite = nullptr;
    gClient->disconnect();
    return false;
  }
  Serial.printf("[a0] connected to %s, MTU %u\n", gDeviceName.c_str(), gClient->getMTU());
  return true;
}

}  // namespace

void begin(const char* nameFilter) {
  gNameFilter = nameFilter ? nameFilter : "";
  gRxQueue = xQueueCreate(16, sizeof(Response));
  NimBLEDevice::init("MGaugeBridge");
  NimBLEDevice::setMTU(517);
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&gScanCallbacks, false);
  scan->setActiveScan(true);
  scan->setInterval(100);
  scan->setWindow(99);
}

void loop() {
  uint32_t now = millis();
  switch (gState) {
    case State::Idle:
      if ((int32_t)(now - gNextAttemptMs) >= 0) {
        gFound = false;
        gState = State::Scanning;
        NimBLEDevice::getScan()->start(5000, false, true);
      }
      break;
    case State::Scanning:
      if (gFound) {
        NimBLEDevice::getScan()->stop();
        gState = State::Connecting;
      }
      break;
    case State::Connecting:
      if (connectFound()) {
        xQueueReset(gRxQueue);
        gState = State::Connected;
      } else {
        gState = State::Idle;
        gNextAttemptMs = now + 2000;
      }
      break;
    case State::Connected:
      break;
  }
}

State state() { return gState; }
const char* deviceName() { return gDeviceName.c_str(); }

bool send(const uint8_t* uds, size_t len) {
  if (gState != State::Connected || !gWrite || len == 0 || len > 1000) return false;
  uint8_t msg[1008];
  msg[0] = kHeaderId;
  msg[1] = 0;
  msg[2] = kEcuRx & 0xFF;
  msg[3] = kEcuRx >> 8;
  msg[4] = kEcuTx & 0xFF;
  msg[5] = kEcuTx >> 8;
  msg[6] = len & 0xFF;
  msg[7] = len >> 8;
  memcpy(msg + 8, uds, len);
  size_t total = len + 8;
  size_t chunk = gClient->getMTU() - 3;
  bool withResponse = !gWrite->canWriteNoResponse();
  if (total <= chunk) return gWrite->writeValue(msg, total, withResponse);

  // larger than one BLE packet: split the same way the bridge expects
  msg[1] |= kFlagSplit;
  if (!gWrite->writeValue(msg, chunk, withResponse)) return false;
  size_t pos = chunk;
  uint8_t part[520];
  uint8_t n = 1;
  while (pos < total) {
    size_t take = min(total - pos, chunk - 2);
    part[0] = kPartialId;
    part[1] = n++;
    memcpy(part + 2, msg + pos, take);
    if (!gWrite->writeValue(part, take + 2, withResponse)) return false;
    pos += take;
  }
  return true;
}

bool receive(Response& out) {
  return gRxQueue && xQueueReceive(gRxQueue, &out, 0) == pdTRUE;
}

}  // namespace a0

#endif  // SOURCE_A0_BLE
