#include "led.h"

#include "config.h"

namespace led {
namespace {
State gState = State::Off;
uint32_t gLastWrite = 0;
uint32_t gLastColor = 0xFFFFFFFF;

void write(uint32_t rgb) {
  if (rgb == gLastColor) return;
  gLastColor = rgb;
#if LED_ENABLE
  rgbLedWrite(LED_PIN, (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
#endif
}

uint32_t scale(uint8_t r, uint8_t g, uint8_t b) {
  return ((uint32_t)(r * LED_BRIGHTNESS / 255) << 16) | ((uint32_t)(g * LED_BRIGHTNESS / 255) << 8) |
         (uint32_t)(b * LED_BRIGHTNESS / 255);
}
}  // namespace

void begin() { write(0); }
void set(State s) { gState = s; }

void loop() {
  uint32_t now = millis();
  if (now - gLastWrite < 20) return;
  gLastWrite = now;
  uint32_t c = 0;
  switch (gState) {
    case State::Off: c = 0; break;
    case State::Ota: c = (now / 100) % 2 ? scale(160, 0, 255) : 0; break;
    case State::Pairing: c = (now / 400) % 2 ? scale(0, 60, 255) : 0; break;
    case State::CanFault: c = scale(255, 0, 0); break;
    case State::NoEcu: c = (now % 2000) < 200 ? scale(255, 120, 0) : 0; break;
    case State::Live: c = scale(0, 160, 0); break;
  }
  write(c);
}

}  // namespace led
