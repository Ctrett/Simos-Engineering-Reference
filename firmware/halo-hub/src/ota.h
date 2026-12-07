// Firmware update over BLE (protocol.md OTA_BEGIN / bulk / OTA_END) with esp_ota_* and a sha256 check,
// plus app rollback confirmation (see README "Firmware updates and rollback").
#pragma once
#include <Arduino.h>

namespace ota {

// Return cmd status codes: 0 ok, 2 bad args, 4 busy, 5 io error, 6 verify failed.
uint8_t begin(uint32_t size, const uint8_t sha256[32]);
// One bulk chunk. Returns false if offset isn't the next expected byte (chunk ignored).
bool write(uint32_t offset, const uint8_t* d, size_t n);
uint8_t end();                   // on 0 the caller replies, then reboots
void abort();
bool active();
uint32_t received();
uint32_t size();

// Rollback: call once at boot and then from loop(). Marks a freshly updated image valid once it has run
// OTA_CONFIRM_AFTER_MS with the radio up.
void bootCheck();
void confirmLoop(bool healthy);
bool pendingVerify();

}  // namespace ota
