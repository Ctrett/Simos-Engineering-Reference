// The gauge polls the ECU itself with UDS 0x22 through a Macchina A0 (BLE ISO-TP bridge).
#include "config.h"
#if SOURCE_A0_BLE
#include "a0_bridge.h"
#include "pids.h"
#include "source.h"

namespace source {
namespace {
struct Request {
  PidId ids[8];
  uint8_t n;
};
Request current;
bool awaiting = false;
uint32_t sentAt = 0, gLast = 0, requestCount = 0, replies = 0;
uint8_t timeouts = 0;
PidId probeQueue[P_COUNT];
uint8_t probeN = 0;

void buildRequest() {
  current.n = 0;
  if (probeN) {
    current.ids[current.n++] = probeQueue[--probeN];
    return;
  }
  const PidId* group;
  uint8_t n;
  uint32_t k = requestCount++;
  if (k % 2 == 0) { group = FAST_GROUP; n = FAST_GROUP_N; }
  else if (k % 4 == 1) { group = SLOW_GROUP; n = SLOW_GROUP_N; }
  else { group = EXTRA_GROUP; n = EXTRA_GROUP_N; }
  for (uint8_t i = 0; i < n && current.n < 8; i++)
    if (PIDS[group[i]].enabled) current.ids[current.n++] = group[i];
}

void sendNext() {
  for (int tries = 0; tries < 3 && !current.n; tries++) buildRequest();
  if (!current.n) return;
  uint8_t buf[1 + 2 * 8];
  size_t len = 0;
  buf[len++] = 0x22;
  for (uint8_t i = 0; i < current.n; i++) {
    buf[len++] = PIDS[current.ids[i]].did >> 8;
    buf[len++] = PIDS[current.ids[i]].did & 0xFF;
  }
  sentAt = millis();
  if (a0::send(buf, len)) awaiting = true;
}

void handleReply(const uint8_t* d, size_t n) {
  if (n >= 3 && d[0] == 0x7F) {
    if (d[1] != 0x22 || d[2] == 0x78) return;
    awaiting = false;
    if (current.n > 1) {
      for (uint8_t i = 0; i < current.n && probeN < P_COUNT; i++) probeQueue[probeN++] = current.ids[i];
    } else if (current.n == 1) {
      PIDS[current.ids[0]].enabled = false;
      Serial.printf("ECU rejected %s (0x%04X), NRC 0x%02X - disabled\n", PIDS[current.ids[0]].name,
                    PIDS[current.ids[0]].did, d[2]);
    }
    current.n = 0;
    return;
  }
  if (n < 1 || d[0] != 0x62) return;
  size_t i = 1;
  while (i + 2 <= n) {
    uint16_t did = (d[i] << 8) | d[i + 1];
    i += 2;
    int idx = findPidByDid(did);
    if (idx < 0) break;
    Pid& p = PIDS[idx];
    if (i + p.len > n) break;
    float raw;
    if (p.len == 1) raw = p.isSigned ? (float)(int8_t)d[i] : (float)d[i];
    else {
      uint16_t u = (d[i] << 8) | d[i + 1];
      raw = p.isSigned ? (float)(int16_t)u : (float)u;
    }
    i += p.len;
    p.value = p.convert(raw);
  }
  awaiting = false;
  current.n = 0;
  timeouts = 0;
  gLast = millis();
  replies++;
}
}  // namespace

void begin() { a0::begin(A0_NAME_FILTER); }

void loop() {
  a0::loop();
  a0::Response r;
  while (a0::receive(r)) handleReply(r.data, r.len);
  if (a0::state() != a0::State::Connected) {
    awaiting = false;
    return;
  }
  uint32_t now = millis();
  if (awaiting && now - sentAt > REQUEST_TIMEOUT_MS) {
    awaiting = false;
    current.n = 0;
    if (timeouts < 255) timeouts++;
  }
  if (!awaiting && now - sentAt >= MIN_REQUEST_GAP_MS) sendNext();
}

uint32_t lastDataAt() { return gLast; }
uint32_t packets() { return replies; }
const char* status() {
  switch (a0::state()) {
    case a0::State::Idle:
    case a0::State::Scanning: return "Searching for A0...";
    case a0::State::Connecting: return "Connecting to A0...";
    case a0::State::Connected:
      if (timeouts > 5) return "No reply from ECU";
      if (!gLast) return "Waiting for ECU...";
      return nullptr;
  }
  return nullptr;
}
const char* name() { return "Macchina A0 (BLE)"; }
}  // namespace source
#endif
