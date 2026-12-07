// The hub's side of the Halo ESP-NOW protocol (spec/protocol.md section 1): network id, pairing,
// HELLO, and dispatch of received SUBSCRIBE / EVENT packets.
#pragma once
#include <Arduino.h>

#include "proto.h"

namespace net {

void begin();                     // radio must be up; loads network id + paired gauges, may open pairing
void loop();

uint32_t myId();                  // 24-bit device id (MAC bytes 3..5)
uint32_t networkId();
int pairedCount();
uint32_t pairedId(int i);
void forgetPaired();

void openPairing(uint8_t seconds);   // 0 closes
bool pairingOpen();
uint8_t pairingSecondsLeft();

void sendData(const halo::proto::Value* v, size_t n);
void sendEvent(const halo::proto::Event& e);

// Implemented by main.cpp.
void onSubscribe(uint32_t sender, const halo::proto::Subscribe& s);
void onEvent(uint32_t sender, const halo::proto::Event& e);
uint16_t helloBatteryMv();
const char* helloName();

}  // namespace net
