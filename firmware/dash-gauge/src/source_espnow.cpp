// Data from the mgauge-bridge dongle: MaxxECU-layout CAN frames wrapped in M-Gauge's
// ESP-NOW packet ("WEGM" + DLC + ID + 8 data bytes), plus frame 0x5F0 with the knock
// pull of every cylinder (bridge firmware from this repo; older bridges only send the
// worst cylinder, which is shown on its own).
#include "config.h"
#if SOURCE_ESPNOW
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "pids.h"
#include "source.h"

namespace source {
namespace {
volatile uint32_t gLast = 0, gPackets = 0;
bool gOk = false, gHaveCylFrame = false;

inline float u16(const uint8_t* p, int at) { return (float)(uint16_t)(p[at] | (p[at + 1] << 8)); }
inline float s16(const uint8_t* p, int at) { return (float)(int16_t)(p[at] | (p[at + 1] << 8)); }
inline void set(PidId id, float v) { PIDS[id].value = v; }
inline void setNz(PidId id, float v) { PIDS[id].value = v == 0 ? NAN : v; }  // 0 = "no data" from the bridge

void onRecv(const esp_now_recv_info_t*, const uint8_t* d, int len) {
  if (len < 20 || memcmp(d, "WEGM", 4) != 0) return;
  uint32_t id = d[8] | (d[9] << 8) | (d[10] << 16) | ((uint32_t)d[11] << 24);
  const uint8_t* p = d + 12;
  switch (id) {
    case 0x520:
      set(P_RPM, u16(p, 0));
      set(P_PEDAL, u16(p, 2) / 10);
      setNz(P_MAP, u16(p, 4) / 10);
      setNz(P_AFR, u16(p, 6) / 1000 * 14.7f);
      break;
    case 0x521: set(P_IGN, s16(p, 4) / 10); break;
    case 0x522: set(P_SPEED, u16(p, 6) / 10); break;
    case 0x527: setNz(P_AFR_SP, u16(p, 6) / 1000 * 14.7f); break;
    case 0x528:
      if (!gHaveCylFrame) {
        float pull = u16(p, 2) / 10;
        int cyl = (int)u16(p, 6);
        const PidId k[4] = {P_KNOCK1, P_KNOCK2, P_KNOCK3, P_KNOCK4};
        for (int c = 0; c < 4; c++) set(k[c], c + 1 == cyl ? -pull : 0);
      }
      break;
    case 0x530:
      setNz(P_BATT, u16(p, 0) / 100);
      setNz(P_AMB_PRESS, u16(p, 2) / 10);
      set(P_IAT, s16(p, 4) / 10);
      set(P_COOLANT, u16(p, 6) / 10);
      break;
    case 0x536:
      setNz(P_GEAR, s16(p, 0));
      set(P_WASTEGATE, u16(p, 2) / 10);
      set(P_OIL, s16(p, 6) / 10);
      break;
    case 0x537: setNz(P_MAP_SP, u16(p, 6) / 10); break;
    case 0x538:
      set(P_TURBO, u16(p, 0) / 10);
      set(P_TORQUE, s16(p, 2) / 10);
      break;
    case 0x5F0:
      gHaveCylFrame = true;
      set(P_KNOCK1, s16(p, 0) / 100);
      set(P_KNOCK2, s16(p, 2) / 100);
      set(P_KNOCK3, s16(p, 4) / 100);
      set(P_KNOCK4, s16(p, 6) / 100);
      break;
    default: return;
  }
  gLast = millis();
  gPackets = gPackets + 1;
}
}  // namespace

void begin() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
  gOk = esp_now_init() == ESP_OK && esp_now_register_recv_cb(onRecv) == ESP_OK;
}
void loop() {}
uint32_t lastDataAt() { return gLast; }
uint32_t packets() { return gPackets; }
const char* status() {
  if (!gOk) return "ESP-NOW init failed";
  if (!gLast) return "Waiting for dongle...";
  if (millis() - gLast > DATA_STALE_MS) return "No data from dongle";
  return nullptr;
}
const char* name() { return "Dongle (ESP-NOW)"; }
}  // namespace source
#endif
