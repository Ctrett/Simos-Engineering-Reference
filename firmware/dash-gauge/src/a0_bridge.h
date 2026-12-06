// BLE client for the esp32-isotp-ble-bridge firmware (Macchina A0 / AMAleg),
// the dongle SimosTools uses. Sends UDS requests to the ECU (0x7E0) and
// returns the ECU's replies (0x7E8).
#pragma once
#include <Arduino.h>

namespace a0 {

enum class State { Idle, Scanning, Connecting, Connected };

struct Response {
  uint16_t len;
  uint8_t data[250];
};

void begin(const char* nameFilter);
void loop();                         // call often: scanning / connecting / reconnecting
State state();
const char* deviceName();
bool send(const uint8_t* uds, size_t len);   // one UDS request to the ECU
bool receive(Response& out);                 // next complete ECU reply, if any

}  // namespace a0
