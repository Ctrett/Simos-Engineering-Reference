// Battery-voltage deep sleep (env:hub), ported from mgauge-bridge. See config.h "Sleep".
#pragma once
#include <Arduino.h>

namespace power {

void bootCheck();                // first thing in setup(): may go straight back to sleep
// Call from loop(): ecuSeen = the ECU has answered since boot, lastReplyAt = millis() of last reply,
// busy = something that must not be interrupted (BLE connected, OTA, firmware on trial).
void loop(bool ecuSeen, uint32_t lastReplyAt, bool busy);
bool vbatFitted();
float vbat();                    // last reading in volts (0 if no divider)

}  // namespace power
