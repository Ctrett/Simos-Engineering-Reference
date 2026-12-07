// ECU transport: one UDS request out, complete UDS replies in.
//   env:hub  -> ISO-TP over the ESP32-S3 TWAI controller + SN65HVD230 (ecu_twai.cpp, from mgauge-bridge)
//   env:demo -> fake Simos 18 that answers 0x22 requests (ecu_demo.cpp)
#pragma once
#include <Arduino.h>

namespace ecu {

struct Response {
  uint16_t len;
  uint8_t data[250];
};

bool begin();
void end();                                  // stop the driver (before deep sleep)
void loop();                                 // call often
bool ready();                                // can send now (driver running, not bus-off)
bool send(const uint8_t* uds, size_t len);   // one UDS request
bool receive(Response& out);                 // next complete reply, if any
const char* name();

}  // namespace ecu
