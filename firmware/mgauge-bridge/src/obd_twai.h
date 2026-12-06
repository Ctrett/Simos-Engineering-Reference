// UDS over ISO-TP (ISO 15765-2) on the ESP32's TWAI controller, for a
// SN65HVD230 transceiver wired to OBD pins 6 (CAN-H) and 14 (CAN-L).
// Talks to the engine ECU: requests on 0x7E0, replies on 0x7E8, 500 kbit/s.
#pragma once
#include <Arduino.h>

namespace obd {

struct Response {
  uint16_t len;
  uint8_t data[250];
};

bool begin(int txPin, int rxPin);
void end();                                  // stop and uninstall the driver (before deep sleep)
void loop();                                 // call often: receives frames, sends flow control
bool ready();                                // driver running and not bus-off
bool send(const uint8_t* uds, size_t len);   // one UDS request (up to 250 bytes)
bool receive(Response& out);                 // next complete reply, if any

}  // namespace obd
