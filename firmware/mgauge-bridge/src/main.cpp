// M-Gauge bridge for Simos 18 (VW/Audi MQB).
//
// Polls the engine ECU with UDS 0x22 (through a SN65HVD230 on the OBD port, or
// through a Macchina A0 over Bluetooth), packs the values into MaxxECU "default
// CAN v1.3" frames, and broadcasts them over ESP-NOW in the packet format an
// M-Gauge ESP-NOW host uses. An M-Gauge in ESP-NOW *client* mode with its stock
// MaxxECU canmap then shows the data, with no wiring to the gauge.
//
// M-Gauge ESP-NOW packet (20 bytes, worked out from a capture of M-Gauge 1.1.0):
//   [0..3]  "WEGM"
//   [4]     0x01   [5] 0x01        (constant in every captured packet)
//   [6..7]  CAN DLC, uint16 little-endian
//   [8..11] CAN ID,  uint32 little-endian
//   [12..19] CAN data, zero-padded to 8 bytes
// sent as a broadcast (FF:FF:FF:FF:FF:FF), one packet per CAN frame.
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#include "config.h"
#include "pids.h"

#if SOURCE_A0_BLE
#include "a0_bridge.h"
#elif SOURCE_TWAI
#include "obd_twai.h"
#elif !SOURCE_DEMO
#error "Build one of the PlatformIO envs: twai, a0_ble or demo"
#endif

// ======================= transport =======================
namespace ecu {
struct Response {
  uint16_t len;
  uint8_t data[250];
};
#if SOURCE_A0_BLE
void begin() { a0::begin(A0_NAME_FILTER); }
void loop() { a0::loop(); }
bool ready() { return a0::state() == a0::State::Connected; }
bool send(const uint8_t* d, size_t n) { return a0::send(d, n); }
bool receive(Response& r) {
  a0::Response x;
  if (!a0::receive(x)) return false;
  r.len = x.len;
  memcpy(r.data, x.data, x.len);
  return true;
}
const char* name() { return "Macchina A0 (BLE)"; }
#elif SOURCE_TWAI
bool okBegin = false;
void begin() { okBegin = obd::begin(TWAI_TX_PIN, TWAI_RX_PIN); }
void loop() { obd::loop(); }
bool ready() { return obd::ready(); }
bool send(const uint8_t* d, size_t n) { return obd::send(d, n); }
bool receive(Response& r) {
  obd::Response x;
  if (!obd::receive(x)) return false;
  r.len = x.len;
  memcpy(r.data, x.data, x.len);
  return true;
}
const char* name() { return "OBD CAN (SN65HVD230)"; }
#else
void begin() {}
void loop() {}
bool ready() { return false; }
bool send(const uint8_t*, size_t) { return false; }
bool receive(Response&) { return false; }
const char* name() { return "demo (fake values)"; }
#endif
}  // namespace ecu

// ======================= ECU polling =======================
struct Request {
  PidId ids[8];
  uint8_t n;
};
Request current;
bool awaiting = false;
uint32_t sentAt = 0, lastReplyAt = 0;
uint32_t requestCount = 0, replyCount = 0;
PidId probeQueue[P_COUNT];
uint8_t probeN = 0;

static inline float val(PidId p) { return PIDS[p].value; }
static inline bool has(PidId p) { return !isnan(PIDS[p].value); }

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

void sendNextRequest() {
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
  if (ecu::send(buf, len)) awaiting = true;
}

void handleReply(const uint8_t* d, size_t n) {
  if (n >= 3 && d[0] == 0x7F) {
    if (d[1] != 0x22) return;
    if (d[2] == 0x78) return;              // response pending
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
  lastReplyAt = millis();
  replyCount++;
}

void pollEcu() {
  ecu::Response r;
  while (ecu::receive(r)) handleReply(r.data, r.len);
  if (!ecu::ready()) {
    awaiting = false;
    return;
  }
  uint32_t now = millis();
  if (awaiting && now - sentAt > REQUEST_TIMEOUT_MS) {
    awaiting = false;
    current.n = 0;
  }
  uint32_t gap = MIN_REQUEST_GAP_MS;
#if SOURCE_TWAI
  // ECU not answering (car off?): only try every 2 s so we don't keep the car's network awake
  if (!lastReplyAt || now - lastReplyAt > 5000) gap = 2000;
#endif
  if (!awaiting && now - sentAt >= gap) sendNextRequest();
}

// ======================= demo values =======================
void demoValues() {
  float t = millis() / 1000.0f;
  float s = (sinf(t * 0.6f) + 1) / 2;          // 0..1, ~10 s cycle
  PIDS[P_RPM].value = 900 + s * 5800;
  PIDS[P_AMB_PRESS].value = 98.0f;
  PIDS[P_MAP].value = 35 + s * 210;
  PIDS[P_MAP_SP].value = 40 + s * 215;
  PIDS[P_PEDAL].value = s * 100;
  PIDS[P_AFR].value = 14.7f - s * 3.0f;
  PIDS[P_AFR_SP].value = 14.7f - s * 3.2f;
  PIDS[P_IGN].value = 25 - s * 22;
  PIDS[P_SPEED].value = s * 180;
  PIDS[P_COOLANT].value = 90 + s * 6;
  PIDS[P_OIL].value = 95 + s * 15;
  PIDS[P_IAT].value = 25 + s * 20;
  PIDS[P_KNOCK1].value = 0;
  PIDS[P_KNOCK2].value = s > 0.9f ? -1.5f : 0;
  PIDS[P_KNOCK3].value = 0;
  PIDS[P_KNOCK4].value = 0;
  PIDS[P_GEAR].value = 1 + (int)(s * 5.99f);
  PIDS[P_BATT].value = 14.1f;
  PIDS[P_TURBO].value = 40 + s * 140;
  PIDS[P_WASTEGATE].value = s * 90;
  PIDS[P_TORQUE].value = s * 420;
  lastReplyAt = millis();
}

// ======================= MaxxECU frames =======================
struct Frame {
  uint32_t id;
  uint8_t dlc;
  uint8_t d[8];
};

// writes v * scale as 16-bit little-endian at byte offset `at`, clamped; NAN -> 0
void put(Frame& f, uint8_t at, float v, float scale, bool isSigned) {
  int32_t x = isnan(v) ? 0 : lroundf(v * scale);
  if (isSigned) x = constrain(x, -32768, 32767);
  else x = constrain(x, 0, 65535);
  f.d[at] = x & 0xFF;
  f.d[at + 1] = (x >> 8) & 0xFF;
}

float lambda(PidId afrPid) { return has(afrPid) ? val(afrPid) / 14.7f : NAN; }

// Maps Simos values onto the MaxxECU default CAN v1.3 layout (M-Gauge's stock canmap.conf).
uint8_t buildFrames(Frame* out) {
  uint8_t n = 0;
  auto frame = [&](uint32_t id) -> Frame& {
    Frame& f = out[n++];
    f.id = id;
    f.dlc = 8;
    memset(f.d, 0, 8);
    return f;
  };
  float lam = lambda(P_AFR);

  Frame& f520 = frame(0x520);
  put(f520, 0, val(P_RPM), 1, false);          // RPM
  put(f520, 2, val(P_PEDAL), 10, false);       // throttle % (accelerator pedal)
  put(f520, 4, val(P_MAP), 10, false);         // MAP kPa (absolute)
  put(f520, 6, lam, 1000, false);              // lambda avg

  Frame& f521 = frame(0x521);
  put(f521, 0, lam, 1000, false);              // lambda A
  put(f521, 4, val(P_IGN), 10, true);          // ignition timing

  Frame& f522 = frame(0x522);
  put(f522, 6, val(P_SPEED), 10, false);       // vehicle speed km/h

  Frame& f527 = frame(0x527);
  put(f527, 6, lambda(P_AFR_SP), 1000, false); // lambda target

  // knock: largest pull of the four cylinders (Simos reports pull as negative degrees)
  float worst = 0;
  int worstCyl = 0;
  const PidId knock[4] = {P_KNOCK1, P_KNOCK2, P_KNOCK3, P_KNOCK4};
  for (int c = 0; c < 4; c++)
    if (has(knock[c]) && fabsf(val(knock[c])) > worst) {
      worst = fabsf(val(knock[c]));
      worstCyl = c + 1;
    }
  Frame& f528 = frame(0x528);
  put(f528, 2, worst, 10, false);              // knock correction deg
  put(f528, 6, worstCyl, 1, false);            // knock cylinder

  Frame& f530 = frame(0x530);
  put(f530, 0, val(P_BATT), 100, false);       // battery V
  put(f530, 2, val(P_AMB_PRESS), 10, false);   // baro kPa
  put(f530, 4, val(P_IAT), 10, true);          // IAT
  put(f530, 6, val(P_COOLANT), 10, false);     // coolant

  Frame& f536 = frame(0x536);
  put(f536, 0, val(P_GEAR), 1, true);          // gear
  put(f536, 2, val(P_WASTEGATE), 10, false);   // "boost solenoid" = wastegate position %
  put(f536, 6, val(P_OIL), 10, true);          // oil temp

  Frame& f537 = frame(0x537);
  put(f537, 6, val(P_MAP_SP), 10, false);      // boost target kPa (absolute)

  Frame& f538 = frame(0x538);
  put(f538, 0, val(P_TURBO), 10, false);       // User Chan 1 = turbo speed krpm
  put(f538, 2, val(P_TORQUE), 10, true);       // User Chan 2 = torque Nm

  // Not part of the MaxxECU layout (M-Gauge ignores it): knock pull per cylinder, deg x100,
  // for the dash-gauge firmware's timing screen.
  Frame& f5f0 = frame(0x5F0);
  for (int c = 0; c < 4; c++) put(f5f0, c * 2, val(knock[c]), 100, true);
  return n;
}

// ======================= ESP-NOW =======================
const uint8_t kBroadcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
bool espNowOk = false;

volatile int16_t txPending = 0;
void onSent(const wifi_tx_info_t*, esp_now_send_status_t) { txPending--; }

void setChannel(uint8_t ch) { esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE); }

bool espNowBegin() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_promiscuous(true);              // allows changing channel without an AP
  setChannel(ESPNOW_CHANNEL ? ESPNOW_CHANNEL : 1);
  esp_wifi_set_promiscuous(false);
  if (esp_now_init() != ESP_OK) return false;
  esp_now_register_send_cb(onSent);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, kBroadcast, 6);
  peer.channel = 0;                            // 0 = whatever channel the radio is on now
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;
  return esp_now_add_peer(&peer) == ESP_OK;
}

void sendFrame(const Frame& f) {
  uint8_t p[20] = {'W', 'E', 'G', 'M', 0x01, 0x01};
  p[6] = f.dlc;
  p[7] = 0;
  p[8] = f.id & 0xFF;
  p[9] = (f.id >> 8) & 0xFF;
  p[10] = (f.id >> 16) & 0xFF;
  p[11] = (f.id >> 24) & 0xFF;
  memcpy(p + 12, f.d, 8);
  if (esp_now_send(kBroadcast, p, sizeof(p)) == ESP_OK) txPending++;
  delayMicroseconds(300);                      // don't overrun the Wi-Fi TX queue
}

// Wait until the radio has actually sent what we queued (before switching channel).
void waitTxDone() {
  uint32_t t0 = millis();
  while (txPending > 0 && millis() - t0 < 20) delayMicroseconds(100);
  txPending = 0;
}

// Send one burst. ESPNOW_CHANNEL 0: repeat it on channels 1-13, because M-Gauge's
// channel isn't fixed (captures showed it on channel 1 one boot and channel 5 another).
void sendBurst(const Frame* frames, uint8_t n) {
  if (ESPNOW_CHANNEL) {
    for (uint8_t i = 0; i < n; i++) sendFrame(frames[i]);
    return;
  }
  for (uint8_t ch = 1; ch <= 13; ch++) {
    setChannel(ch);
    for (uint8_t i = 0; i < n; i++) sendFrame(frames[i]);
    waitTxDone();
  }
}

// ======================= sleep (twai) =======================
#if SOURCE_TWAI && SLEEP_ENABLE
#include <esp_sleep.h>
#include <driver/gpio.h>
#define USE_SLEEP 1

RTC_DATA_ATTR bool rtcSkipCanWake = false;     // last CAN wake-up didn't find the ECU
bool vbatFitted = false;

float readVbat() {
  uint32_t mv = 0;
  for (int i = 0; i < 16; i++) mv += analogReadMilliVolts(VBAT_ADC_PIN);
  return mv / 16.0f / 1000.0f * (VBAT_R_TOP_K + VBAT_R_BOTTOM_K) / VBAT_R_BOTTOM_K;
}

// A floating pin can read anything; with a pull-down it reads ~0 unless the divider is there.
bool detectDivider() {
  analogReadMilliVolts(VBAT_ADC_PIN);
  gpio_pulldown_en((gpio_num_t)VBAT_ADC_PIN);
  delay(2);
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(VBAT_ADC_PIN);
  gpio_pulldown_dis((gpio_num_t)VBAT_ADC_PIN);
  return mv / 8 > 300;
}

void goToSleep(bool allowCanWake) {
  Serial.printf("# sleeping (check every %d s%s)\n", SLEEP_CHECK_S, allowCanWake ? ", or on CAN traffic" : "");
  Serial.flush();
  obd::end();
  esp_now_deinit();
  WiFi.mode(WIFI_OFF);
  esp_sleep_enable_timer_wakeup((uint64_t)SLEEP_CHECK_S * 1000000ULL);
  if (allowCanWake) esp_sleep_enable_ext0_wakeup((gpio_num_t)TWAI_RX_PIN, 0);  // CAN dominant bit = low
  esp_deep_sleep_start();
}

// Called first thing in setup(): on a timer wake-up, go straight back to sleep
// unless the engine is running, without starting the radio.
void sleepCheckAtBoot() {
  vbatFitted = detectDivider();
  if (!vbatFitted) {
    Serial.println("# no battery divider on VBAT_ADC_PIN - sleep disabled");
    return;
  }
  esp_sleep_wakeup_cause_t why = esp_sleep_get_wakeup_cause();
  float v = readVbat();
  if (why == ESP_SLEEP_WAKEUP_TIMER && v < VBAT_RUN_V) goToSleep(!rtcSkipCanWake);
  if (why == ESP_SLEEP_WAKEUP_TIMER) rtcSkipCanWake = false;     // engine running: normal start
  Serial.printf("# woke up: %s, battery %.1f V\n",
                why == ESP_SLEEP_WAKEUP_TIMER ? "engine running" : why == ESP_SLEEP_WAKEUP_EXT0 ? "CAN traffic" : "power on", v);
  if (why == ESP_SLEEP_WAKEUP_EXT0) rtcSkipCanWake = true;      // cleared again once the ECU answers
}

uint32_t lastVbatAt = 0;
float vbatNow = 0;
void sleepCheckLoop() {
  if (!vbatFitted) return;
  uint32_t now = millis();
  if (now - lastVbatAt < 1000) return;
  lastVbatAt = now;
  vbatNow = readVbat();
  if (replyCount) rtcSkipCanWake = false;
  uint32_t quietFor = lastReplyAt ? now - lastReplyAt : now;
  if (quietFor > SLEEP_AFTER_MS && vbatNow < VBAT_STAY_V) goToSleep(!rtcSkipCanWake);
}
#else
#define USE_SLEEP 0
#endif

// ======================= main =======================
uint32_t lastSendAt = 0, lastLogAt = 0, framesSent = 0;

void setup() {
  Serial.begin(115200);
  delay(300);
#if USE_SLEEP
  sleepCheckAtBoot();
#endif
  if (ESPNOW_CHANNEL) Serial.printf("\n# M-Gauge bridge, source: %s, ESP-NOW channel %d\n", ecu::name(), ESPNOW_CHANNEL);
  else Serial.printf("\n# M-Gauge bridge, source: %s, ESP-NOW on all channels 1-13\n", ecu::name());
  espNowOk = espNowBegin();
  Serial.println(espNowOk ? "# ESP-NOW ready" : "# ESP-NOW init FAILED");
  ecu::begin();
#if SOURCE_TWAI
  if (!ecu::okBegin) Serial.println("# TWAI driver failed to start - check pins in config.h");
#endif
}

void loop() {
  ecu::loop();
#if USE_SLEEP
  sleepCheckLoop();
#endif
#if SOURCE_DEMO
  demoValues();
#else
  pollEcu();
#endif
  uint32_t now = millis();
  bool fresh = lastReplyAt && now - lastReplyAt < DATA_STALE_MS;
  if (espNowOk && fresh && now - lastSendAt >= SEND_INTERVAL_MS) {
    lastSendAt = now;
    Frame frames[12];
    uint8_t n = buildFrames(frames);
    sendBurst(frames, n);
    framesSent += n;
  }
  if (now - lastLogAt >= 1000) {
    lastLogAt = now;
    Serial.printf("link=%s replies=%lu sent=%lu | rpm=%.0f map=%.1fkPa tgt=%.1f iat=%.1f clt=%.1f oil=%.1f lam=%.3f ign=%.1f\n",
                  SOURCE_DEMO ? "demo" : (ecu::ready() ? "up" : "down"), (unsigned long)replyCount,
                  (unsigned long)framesSent, val(P_RPM), val(P_MAP), val(P_MAP_SP), val(P_IAT), val(P_COOLANT),
                  val(P_OIL), lambda(P_AFR), val(P_IGN));
#if USE_SLEEP
    if (vbatFitted) Serial.printf("  battery=%.1fV\n", vbatNow);
#endif
  }
  delay(1);
}
