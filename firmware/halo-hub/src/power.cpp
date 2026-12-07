#include "power.h"

#include "config.h"

#if HUB_SOURCE_TWAI && SLEEP_ENABLE
#include <driver/gpio.h>
#include <esp_sleep.h>

#include "ecu.h"
#include "radio.h"

namespace power {
namespace {

RTC_DATA_ATTR bool rtcSkipCanWake = false;     // last CAN wake-up didn't find the ECU
bool gFitted = false;
uint32_t gLastAt = 0;
float gVbat = 0;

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

[[noreturn]] void goToSleep(bool allowCanWake) {
  Serial.printf("# sleeping (check every %d s%s)\n", SLEEP_CHECK_S, allowCanWake ? ", or on CAN traffic" : "");
  Serial.flush();
  ecu::end();
  radio::end();
  esp_sleep_enable_timer_wakeup((uint64_t)SLEEP_CHECK_S * 1000000ULL);
  if (allowCanWake) esp_sleep_enable_ext0_wakeup((gpio_num_t)TWAI_RX_PIN, 0);  // CAN dominant bit = low
  esp_deep_sleep_start();
}

}  // namespace

void bootCheck() {
  gFitted = detectDivider();
  if (!gFitted) {
    Serial.println("# no battery divider on VBAT_ADC_PIN - sleep disabled");
    return;
  }
  esp_sleep_wakeup_cause_t why = esp_sleep_get_wakeup_cause();
  gVbat = readVbat();
  if (why == ESP_SLEEP_WAKEUP_TIMER && gVbat < VBAT_RUN_V) goToSleep(!rtcSkipCanWake);
  if (why == ESP_SLEEP_WAKEUP_TIMER) rtcSkipCanWake = false;     // engine running: normal start
  Serial.printf("# woke up: %s, battery %.1f V\n",
                why == ESP_SLEEP_WAKEUP_TIMER ? "engine running"
                : why == ESP_SLEEP_WAKEUP_EXT0 ? "CAN traffic"
                                               : "power on",
                gVbat);
  if (why == ESP_SLEEP_WAKEUP_EXT0) rtcSkipCanWake = true;      // cleared again once the ECU answers
}

void loop(bool ecuSeen, uint32_t lastReplyAt, bool busy) {
  if (!gFitted) return;
  uint32_t now = millis();
  if (now - gLastAt < 1000) return;
  gLastAt = now;
  gVbat = readVbat();
  if (ecuSeen) rtcSkipCanWake = false;
  uint32_t quietFor = ecuSeen ? now - lastReplyAt : now;
  if (!busy && quietFor > SLEEP_AFTER_MS && gVbat < VBAT_STAY_V) goToSleep(!rtcSkipCanWake);
}

bool vbatFitted() { return gFitted; }
float vbat() { return gVbat; }

}  // namespace power

#else

namespace power {
void bootCheck() {}
void loop(bool, uint32_t, bool) {}
bool vbatFitted() { return false; }
float vbat() { return 0; }
}  // namespace power

#endif
