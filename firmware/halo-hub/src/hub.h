// Hooks main.cpp offers to the BLE service.
#pragma once
#include <Arduino.h>

#include "proto.h"

namespace hub {

String infoJson();                                       // the `info` characteristic / INFO op
void setLive(uint8_t rateHz, const uint16_t* ch, int n); // BLE LIVE (n = 0 stops)
void sendEvent(const halo::proto::Event& e);             // BLE EVENT op: to the car network + local
void settingsChanged();                                  // after a successful SET

}  // namespace hub
