// ESP-NOW transport: broadcast send/receive on a fixed Wi-Fi channel, plus the M-Gauge WEGM burst.
#pragma once
#include <Arduino.h>

namespace radio {

struct Rx {
  uint8_t mac[6];
  uint8_t len;
  uint8_t d[250];
};

bool begin(uint8_t channel);
void end();
bool ok();
const uint8_t* mac();                              // station MAC; device id = bytes 3..5
bool send(const uint8_t* d, size_t n);             // broadcast on the Halo channel
bool receive(Rx& out);                             // next received packet, if any
// One burst of 20-byte WEGM packets: on the Halo channel, or on channels 1-13 when sweep is set
// (returns to the Halo channel afterwards).
void sendWegmBurst(const uint8_t (*pkts)[20], int n, bool sweep);
uint32_t sendFailures();

}  // namespace radio
