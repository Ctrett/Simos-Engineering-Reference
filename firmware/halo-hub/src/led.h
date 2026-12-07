// Status LED (WS2812 on the DevKitC-1). See README "Status LED".
#pragma once
#include <Arduino.h>

namespace led {

enum class State : uint8_t {
  Off,
  Ota,          // purple, fast blink
  Pairing,      // blue, blink
  CanFault,     // red, solid
  NoEcu,        // amber, slow blink
  Live,         // green, solid: ECU answering, DATA going out
};

void begin();
void set(State s);
void loop();

}  // namespace led
