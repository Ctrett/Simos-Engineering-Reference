// ISO-TP (ISO 15765-2) over the ESP32-S3 TWAI controller, for a SN65HVD230 transceiver wired to
// OBD pins 6 (CAN-H) and 14 (CAN-L). Engine ECU: requests on 0x7E0, replies on 0x7E8, 500 kbit/s.
// Taken from firmware/mgauge-bridge (obd_twai.cpp, verified on hardware), wrapped as ecu::.
#include "config.h"
#include "ecu.h"
#if HUB_SOURCE_TWAI
#include "channels_gen.h"

#include <driver/twai.h>

namespace ecu {
namespace {

constexpr uint32_t kTxId = halo::SIMOS18_TX;
constexpr uint32_t kRxId = halo::SIMOS18_RX;
constexpr uint8_t kPad = 0xAA;          // VW ECUs expect every frame padded to 8 bytes
constexpr uint32_t kFcTimeoutMs = 150;  // wait for the ECU's flow control

bool gRunning = false;
uint32_t gRecoverAt = 0;

// ---- receive (ECU -> us) ----
uint8_t gRx[sizeof(Response::data)];
size_t gRxLen = 0, gRxNeed = 0;
uint8_t gRxSeq = 0;
bool gRxActive = false;
Response gReady[4];
uint8_t gReadyHead = 0, gReadyTail = 0;

// ---- transmit (us -> ECU), multi-frame requests ----
uint8_t gTx[256];
size_t gTxLen = 0, gTxPos = 0;
uint8_t gTxSeq = 0;
bool gTxWaitFc = false;
uint32_t gTxFcDeadline = 0;

bool sendFrame(const uint8_t* d, uint8_t n) {
  twai_message_t m = {};
  m.identifier = kTxId;
  m.data_length_code = 8;
  memset(m.data, kPad, 8);
  memcpy(m.data, d, n);
  return twai_transmit(&m, pdMS_TO_TICKS(5)) == ESP_OK;
}

void push(const uint8_t* d, size_t n) {
  uint8_t next = (gReadyHead + 1) % 4;
  if (next == gReadyTail) return;       // queue full, drop
  gReady[gReadyHead].len = n;
  memcpy(gReady[gReadyHead].data, d, n);
  gReadyHead = next;
}

void sendConsecutive(uint8_t stMinMs) {
  while (gTxPos < gTxLen) {
    uint8_t f[8];
    f[0] = 0x20 | (gTxSeq++ & 0x0F);
    size_t take = min((size_t)7, gTxLen - gTxPos);
    memcpy(f + 1, gTx + gTxPos, take);
    gTxPos += take;
    if (!sendFrame(f, 1 + take)) return;
    if (gTxPos < gTxLen) delay(max<uint8_t>(stMinMs, 1));
  }
}

void onFrame(const twai_message_t& m) {
  if (m.identifier != kRxId || m.extd || m.rtr || m.data_length_code < 1) return;
  const uint8_t* d = m.data;
  switch (d[0] >> 4) {
    case 0x0: {                          // single frame
      uint8_t n = d[0] & 0x0F;
      if (n >= 1 && n <= 7) push(d + 1, n);
      gRxActive = false;
      break;
    }
    case 0x1: {                          // first frame of a long reply
      gRxNeed = ((d[0] & 0x0F) << 8) | d[1];
      if (gRxNeed > sizeof(gRx) || gRxNeed < 8) { gRxActive = false; break; }
      memcpy(gRx, d + 2, 6);
      gRxLen = 6;
      gRxSeq = 1;
      gRxActive = true;
      const uint8_t fc[3] = {0x30, 0x00, 0x00};   // clear to send, no block limit, no gap
      sendFrame(fc, 3);
      break;
    }
    case 0x2: {                          // consecutive frame
      if (!gRxActive || (d[0] & 0x0F) != (gRxSeq & 0x0F)) { gRxActive = false; break; }
      gRxSeq++;
      size_t take = min((size_t)7, gRxNeed - gRxLen);
      memcpy(gRx + gRxLen, d + 1, take);
      gRxLen += take;
      if (gRxLen >= gRxNeed) {
        gRxActive = false;
        push(gRx, gRxNeed);
      }
      break;
    }
    case 0x3: {                          // flow control for our long request
      if (!gTxWaitFc) break;
      uint8_t flag = d[0] & 0x0F;
      if (flag == 1) { gTxFcDeadline = millis() + kFcTimeoutMs; break; }  // wait
      gTxWaitFc = false;
      if (flag != 0) break;              // overflow / abort
      uint8_t st = d[2] <= 0x7F ? d[2] : 1;   // 0xF1-0xF9 = 100-900 us, round up to 1 ms
      sendConsecutive(st);               // our requests are short: ignore block size
      break;
    }
  }
}

}  // namespace

bool begin() {
  twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT((gpio_num_t)TWAI_TX_PIN, (gpio_num_t)TWAI_RX_PIN, TWAI_MODE_NORMAL);
  g.rx_queue_len = 32;
  g.tx_queue_len = 8;
  twai_timing_config_t t = TWAI_TIMING_CONFIG_500KBITS();
  // only accept 0x7E8 (standard ID sits in the top 11 bits of the acceptance code)
  twai_filter_config_t f = {.acceptance_code = kRxId << 21, .acceptance_mask = ~(0x7FFu << 21), .single_filter = true};
  if (twai_driver_install(&g, &t, &f) != ESP_OK) return false;
  gRunning = twai_start() == ESP_OK;
  return gRunning;
}

void end() {
  if (!gRunning) return;
  twai_stop();
  twai_driver_uninstall();
  gRunning = false;
}

void loop() {
  if (!gRunning) return;
  twai_status_info_t s;
  if (twai_get_status_info(&s) == ESP_OK) {
    if (s.state == TWAI_STATE_BUS_OFF) {
      // usually the car is off (nobody ACKs our frames); retry every few seconds
      if ((int32_t)(millis() - gRecoverAt) >= 0) {
        twai_initiate_recovery();
        gRecoverAt = millis() + 3000;
      }
      return;
    }
    if (s.state == TWAI_STATE_STOPPED) {
      twai_start();
      return;
    }
  }
  twai_message_t m;
  while (twai_receive(&m, 0) == ESP_OK) onFrame(m);
  if (gTxWaitFc && (int32_t)(millis() - gTxFcDeadline) >= 0) gTxWaitFc = false;
}

bool ready() {
  twai_status_info_t s;
  return gRunning && twai_get_status_info(&s) == ESP_OK && s.state == TWAI_STATE_RUNNING;
}

bool send(const uint8_t* uds, size_t len) {
  if (!ready() || len == 0 || len > sizeof(Response::data) || gTxWaitFc) return false;
  if (len <= 7) {
    uint8_t f[8];
    f[0] = len;
    memcpy(f + 1, uds, len);
    return sendFrame(f, 1 + len);
  }
  memcpy(gTx, uds, len);
  gTxLen = len;
  uint8_t f[8];
  f[0] = 0x10 | (len >> 8);
  f[1] = len & 0xFF;
  memcpy(f + 2, gTx, 6);
  gTxPos = 6;
  gTxSeq = 1;
  gTxWaitFc = true;
  gTxFcDeadline = millis() + kFcTimeoutMs;
  if (!sendFrame(f, 8)) { gTxWaitFc = false; return false; }
  return true;
}

bool receive(Response& out) {
  if (gReadyTail == gReadyHead) return false;
  out = gReady[gReadyTail];
  gReadyTail = (gReadyTail + 1) % 4;
  return true;
}

const char* name() { return "OBD CAN (SN65HVD230)"; }

}  // namespace ecu

#endif  // HUB_SOURCE_TWAI
