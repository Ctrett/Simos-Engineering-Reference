// Halo BLE service (spec/protocol.md section 2) for the phone app: info, live, cmd, bulk.
// Hub ops: INFO, GET, SET, LIVE, OTA_BEGIN, OTA_END, REBOOT, PAIR, EVENT. File ops answer "unknown op".
#pragma once
#include <Arduino.h>

#include "proto.h"

namespace ble {

void begin(uint32_t deviceId, uint32_t networkId);
void loop();                      // processes queued cmd / bulk writes (call often)
bool connected();
// Values from one poll response; forwarded on `live` if the app subscribed to them (LIVE op).
void sendLive(const halo::proto::Value* v, size_t n);

}  // namespace ble
