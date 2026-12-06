// LC76G GNSS on the Waveshare -G board. Read over I2C (Quectel's I2C protocol,
// addresses 0x50/0x54/0x58) and, if the board routes it, over UART on GPIO18/17.
#pragma once
#include <Arduino.h>

namespace gps {

struct Fix {
  bool valid = false;     // RMC status 'A'
  double lat = 0, lon = 0;
  float speedKmh = 0;
  float course = 0;       // degrees true
  uint8_t sats = 0;
  float hdop = 99;
  float alt = 0;
  double tod = 0;         // UTC seconds of day of this fix (used for timing)
  uint32_t ms = 0;        // millis() when it arrived
  uint32_t seq = 0;       // +1 per RMC sentence
};

void begin();
void loop();              // call often; non-blocking
const Fix& fix();
bool present();           // any NMEA seen in the last 3 s
float rateHz();           // measured fixes per second
const char* via();        // "I2C", "UART" or "-"

}  // namespace gps
