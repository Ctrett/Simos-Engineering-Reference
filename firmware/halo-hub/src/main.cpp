// Halo hub for Simos 18 (VW/Audi MQB). See README.md and spec/.
//
//   ECU (UDS 0x22 over ISO-TP, or the demo fake ECU)
//     -> PollScheduler (lib/halo_core): polls the union of what the gauges subscribed to
//     -> each reply: values table, ESP-NOW DATA (immediately), BLE live, alerts + shift light
//   every 100 ms (M-Gauge compatibility on): MaxxECU frames as WEGM packets
//   every 2 s: HELLO; while pairing is open: PAIR offers
#include <Arduino.h>
#include <ArduinoJson.h>

#include "alerts.h"
#include "ble_svc.h"
#include "channels_gen.h"
#include "config.h"
#include "ecu.h"
#include "hub.h"
#include "hub_net.h"
#include "led.h"
#include "maxx.h"
#include "ota.h"
#include "power.h"
#include "proto.h"
#include "radio.h"
#include "scheduler.h"
#include "settings.h"

using namespace halo;

namespace {

constexpr uint32_t SUB_HUB = 0xFF000001;   // the hub's own needs (alerts, M-Gauge frames), background
constexpr uint32_t SUB_BLE = 0xFF000002;   // phone app LIVE

PollScheduler::Config schedConfig() {
  PollScheduler::Config c;
  c.minGapMs = MIN_REQUEST_GAP_MS;
  c.timeoutMs = REQUEST_TIMEOUT_MS;
  c.idleScale = IDLE_RATE_SCALE;
#if HUB_SOURCE_DEMO
  c.noEcuGapMs = MIN_REQUEST_GAP_MS;          // the fake ECU is always there
#endif
  return c;
}

PollScheduler gSched(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS, schedConfig());
float gVal[CHANNEL_COUNT];
uint32_t gAt[CHANNEL_COUNT];
AlertEngine gAlerts;
ShiftLight gShift;
uint8_t gClearRepeats[AlertEngine::MAX_RULES];
bool gCompat = MGAUGE_COMPAT_DEFAULT;
bool gEcuBegun = false;
uint32_t gDataPackets = 0, gWegmBursts = 0;
uint32_t gLastWegmAt = 0, gLastRepeatAt = 0, gLastStatusAt = 0;

int chIndex(uint16_t id) {
  for (int i = 0; i < CHANNEL_COUNT; i++)
    if (CHANNELS[i].id == id) return i;
  return -1;
}

// Current value of a channel (derived ones computed), NaN if unknown or stale.
float value(uint16_t ch) {
  if (const DerivedChannel* d = derivedById(ch)) {
    float in[4];
    for (int k = 0; k < d->count; k++) {
      in[k] = value(d->sources[k]);
      if (isnan(in[k])) return NAN;
    }
    return d->compute(in);
  }
  int i = chIndex(ch);
  if (i < 0 || !gAt[i] || millis() - gAt[i] > DATA_STALE_MS) return NAN;
  return gVal[i];
}

float maxxGet(uint16_t ch, void*) { return value(ch); }

bool ecuFresh() { return gSched.everReplied() && millis() - gSched.lastReplyAt() < DATA_STALE_MS; }

// ---------------- alerts / shift ----------------

void sendAlert(uint16_t ch, uint8_t level) {
  proto::Event e;
  e.type = proto::EV_ALERT;
  e.channel = ch;
  e.level = level;
  net::sendEvent(e);
}

void sendShift(uint8_t level) {
  proto::Event e;
  e.type = proto::EV_SHIFT;
  e.level = level;
  net::sendEvent(e);
}

void evaluateAlerts() {
  for (int i = 0; i < gAlerts.count(); i++) {
    uint16_t ch = gAlerts.rule(i).channel;
    uint8_t lv;
    if (gAlerts.update(ch, value(ch), &lv) < 0) continue;
    sendAlert(ch, lv);
    gClearRepeats[i] = lv == 0 ? 2 : 0;          // a lost "clear" would leave gauges flashing
    Serial.printf("# alert %s level %u (%.1f)\n", channelById(ch) ? channelById(ch)->key : "?", lv, value(ch));
  }
}

void repeatEvents() {
  uint32_t now = millis();
  if (now - gLastRepeatAt < EVENT_REPEAT_MS) return;
  gLastRepeatAt = now;
  for (int i = 0; i < gAlerts.count(); i++) {
    uint16_t ch = gAlerts.rule(i).channel;
    if (gAlerts.level(i) && isnan(value(ch)) && gAlerts.reset(i)) gClearRepeats[i] = 3;   // went stale
    if (gAlerts.level(i) && !gAlerts.acked(i)) sendAlert(ch, gAlerts.level(i));
    else if (gClearRepeats[i]) {
      gClearRepeats[i]--;
      sendAlert(ch, 0);
    }
  }
  if (gShift.update(value(CH_RPM)) || gShift.level()) sendShift(gShift.level());
}

// ---------------- poll replies ----------------

void onValues(const PollValue* pv, int n) {
  uint32_t now = millis();
  proto::Value v[PollScheduler::MAX_DIDS];
  bool rpm = false;
  for (int k = 0; k < n; k++) {
    int i = chIndex(pv[k].channel);
    if (i >= 0) {
      gVal[i] = pv[k].value;
      gAt[i] = now ? now : 1;
    }
    v[k] = {pv[k].channel, pv[k].value};
    rpm |= pv[k].channel == CH_RPM;
  }
  net::sendData(v, n);                           // no fixed tick: latency = ECU latency + ~2 ms
  gDataPackets++;
  ble::sendLive(v, n);
  evaluateAlerts();
  if (rpm && gShift.update(value(CH_RPM))) sendShift(gShift.level());
}

void pollEcu() {
  ecu::loop();
  uint32_t now = millis();
  ecu::Response r;
  while (ecu::receive(r)) {
    PollValue v[PollScheduler::MAX_DIDS];
    int n = gSched.handleResponse(r.data, r.len, now, v, PollScheduler::MAX_DIDS);
    if (n > 0) onValues(v, n);
  }
  gSched.tick(now);
  if (!ecu::ready()) return;
  uint8_t req[1 + 2 * PollScheduler::MAX_DIDS];
  size_t len = gSched.nextRequest(now, req, sizeof req);
  if (len && !ecu::send(req, len)) gSched.requestNotSent();
}

// ---------------- M-Gauge compatibility ----------------

void sendWegm() {
  uint32_t now = millis();
  if (!gCompat || !radio::ok() || !ecuFresh() || now - gLastWegmAt < MGAUGE_INTERVAL_MS) return;
  gLastWegmAt = now;
  MaxxFrame f[MAXX_MAX_FRAMES];
  int n = buildMaxxFrames(maxxGet, nullptr, f);
  uint8_t pkts[MAXX_MAX_FRAMES][WEGM_PACKET];
  for (int i = 0; i < n; i++) encodeWegm(f[i], pkts[i]);
  radio::sendWegmBurst(pkts, n, MGAUGE_SWEEP_ALL_CHANNELS);
  gWegmBursts++;
}

// ---------------- settings ----------------

void applySettings() {
  const settings::Data& d = settings::get();
  gAlerts.clear();
  for (int i = 0; i < d.alertCount; i++) gAlerts.add(d.alerts[i]);
  memset(gClearRepeats, 0, sizeof gClearRepeats);
  gShift.set(d.shiftRpm, d.shiftCount);
  gCompat = d.mgaugeCompat;
  // the hub's own channels: alert channels, plus everything the M-Gauge frames show
  uint16_t ch[64];
  int n = 0;
  for (int i = 0; i < gAlerts.count() && n < 64; i++) ch[n++] = gAlerts.rule(i).channel;
  if (gCompat) n += maxxChannels(ch + n, 64 - n);
  gSched.subscribe(SUB_HUB, 0, ch, n, millis(), UINT32_MAX, true);
  Serial.printf("# settings: name \"%s\", %d alert(s), %d shift stage(s), M-Gauge compat %s\n", d.name,
                gAlerts.count(), gShift.stages(), gCompat ? "on" : "off");
}

// ---------------- status ----------------

void updateLed() {
  if (ota::active()) led::set(led::State::Ota);
  else if (net::pairingOpen()) led::set(led::State::Pairing);
  else if (HUB_SOURCE_TWAI && (!gEcuBegun || !ecu::ready())) led::set(led::State::CanFault);
  else if (ecuFresh()) led::set(led::State::Live);
  else led::set(led::State::NoEcu);
  led::loop();
}

void printStatus() {
  uint32_t now = millis();
  if (now - gLastStatusAt < 1000) return;
  gLastStatusAt = now;
  const PollScheduler::Stats& s = gSched.stats();
  Serial.printf("ecu=%s req=%lu rep=%lu to=%lu nrc=%lu drop=%lu | gauges=%d paired=%d net=%08lX%s ble=%d data=%lu wegm=%lu"
                " | rpm=%.0f map=%.1f oil=%.1f lam=%.3f shift=%u\n",
                !ecu::ready() ? "down" : ecuFresh() ? "up" : "quiet", (unsigned long)s.requests, (unsigned long)s.replies,
                (unsigned long)s.timeouts, (unsigned long)s.nrcs, (unsigned long)s.dropped, gSched.subscriberCount(now),
                net::pairedCount(), (unsigned long)net::networkId(), net::pairingOpen() ? " PAIRING" : "",
                ble::connected(), (unsigned long)gDataPackets, (unsigned long)gWegmBursts, value(CH_RPM), value(CH_MAP),
                value(CH_OIL_TEMP), value(CH_LAMBDA), gShift.level());
  if (power::vbatFitted()) Serial.printf("  battery=%.1fV\n", power::vbat());
}

void serialCommands() {
  while (Serial.available()) {
    int c = Serial.read();
    if (c == 'p') net::openPairing(PAIR_WINDOW_BOOT_S);
    else if (c == 'f') {
      net::forgetPaired();
      Serial.println("# paired gauges forgotten");
    } else if (c == 'i') Serial.println(hub::infoJson());
    else if (c == '?') Serial.println("# p = open pairing 60 s, f = forget paired gauges, i = info JSON");
  }
}

}  // namespace

// ---------------- hooks ----------------

namespace net {
void onSubscribe(uint32_t sender, const proto::Subscribe& s) {
  if (!gSched.subscribe(sender, s.rateHz, s.channels, s.count, millis()))
    Serial.printf("# too many subscribers, ignoring %06lX\n", (unsigned long)sender);
}
void onEvent(uint32_t, const proto::Event& e) {
  if (e.type == proto::EV_ALERT_ACK) gAlerts.ack(e.channel);
}
uint16_t helloBatteryMv() {
  float v = power::vbatFitted() ? power::vbat() : value(CH_BATT);
  return isnan(v) || v <= 0 ? 0 : (uint16_t)lroundf(v * 1000);
}
const char* helloName() { return settings::get().name; }
}  // namespace net

namespace hub {
String infoJson() {
  JsonDocument d;
  char buf[12];
  d["kind"] = "hub";
  snprintf(buf, sizeof buf, "%06lX", (unsigned long)net::myId());
  d["id"] = buf;
  d["fw"] = FW_VERSION_STR;
  d["board"] = BOARD_NAME;
  d["caps"].add("can");
  snprintf(buf, sizeof buf, "%08lX", (unsigned long)net::networkId());
  d["network"] = buf;
  d["role"] = "hub";
  d["name"] = settings::get().name;
  d["paired"] = net::pairedCount();
  d["pairing"] = net::pairingSecondsLeft();
  String s;
  serializeJson(d, s);
  return s;
}
void setLive(uint8_t rateHz, const uint16_t* ch, int n) {
  if (n <= 0) gSched.unsubscribe(SUB_BLE);
  else gSched.subscribe(SUB_BLE, rateHz, ch, n, millis(), UINT32_MAX);
}
void sendEvent(const proto::Event& e) {
  net::sendEvent(e);
  net::onEvent(net::myId(), e);
}
void settingsChanged() { applySettings(); }
}  // namespace hub

// ---------------- main ----------------

void setup() {
  Serial.begin(115200);
  delay(300);
  power::bootCheck();                            // may go straight back to sleep
  ota::bootCheck();
  led::begin();
  for (int i = 0; i < CHANNEL_COUNT; i++) gVal[i] = NAN;
  settings::begin();
  Serial.printf("\n# Halo hub %s, source: %s, ESP-NOW channel %d\n", FW_VERSION_STR, ecu::name(), HALO_WIFI_CHANNEL);
  if (!radio::begin(HALO_WIFI_CHANNEL)) Serial.println("# ESP-NOW init FAILED");
  net::begin();
  Serial.printf("# device %06lX, network %08lX, %d gauge(s) paired\n", (unsigned long)net::myId(),
                (unsigned long)net::networkId(), net::pairedCount());
  ble::begin(net::myId(), net::networkId());
  gEcuBegun = ecu::begin();
  if (!gEcuBegun) Serial.println("# CAN driver failed to start - check pins in config.h");
  applySettings();
  Serial.println("# serial: p = pairing, f = forget gauges, i = info");
}

void loop() {
  ble::loop();
  net::loop();
  pollEcu();
  sendWegm();
  repeatEvents();
  power::loop(gSched.everReplied(), gSched.lastReplyAt(), ble::connected() || ota::active() || ota::pendingVerify());
  ota::confirmLoop(radio::ok());
  updateLed();
  printStatus();
  serialCommands();
  delay(1);
}
