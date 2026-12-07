#include "ota.h"

#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>

#include "config.h"

// The Arduino core marks a pending image valid right at startup unless this hook says "later".
// We confirm it ourselves after OTA_CONFIRM_AFTER_MS (ota::confirmLoop), so a build that crashes or
// hangs early is rolled back by the bootloader (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y in the
// Arduino-ESP32 3.x bootloader).
extern "C" bool verifyRollbackLater() { return true; }

namespace ota {
namespace {

bool gActive = false;
esp_ota_handle_t gHandle = 0;
const esp_partition_t* gPart = nullptr;
uint32_t gSize = 0, gReceived = 0;
uint8_t gWant[32];
mbedtls_sha256_context gSha;
bool gPending = false;

}  // namespace

uint8_t begin(uint32_t size, const uint8_t sha256[32]) {
  if (gActive) abort();
  gPart = esp_ota_get_next_update_partition(nullptr);
  if (!gPart) return 5;
  if (size == 0 || size > gPart->size) return 2;
  if (esp_ota_begin(gPart, OTA_WITH_SEQUENTIAL_WRITES, &gHandle) != ESP_OK) return 5;
  gSize = size;
  gReceived = 0;
  memcpy(gWant, sha256, 32);
  mbedtls_sha256_init(&gSha);
  mbedtls_sha256_starts(&gSha, 0);
  gActive = true;
  return 0;
}

bool write(uint32_t offset, const uint8_t* d, size_t n) {
  if (!gActive || offset != gReceived || gReceived + n > gSize) return false;
  if (esp_ota_write(gHandle, d, n) != ESP_OK) {
    abort();
    return false;
  }
  mbedtls_sha256_update(&gSha, d, n);
  gReceived += n;
  return true;
}

uint8_t end() {
  if (!gActive) return 2;
  uint8_t got[32];
  mbedtls_sha256_finish(&gSha, got);
  mbedtls_sha256_free(&gSha);
  gActive = false;
  if (gReceived != gSize || memcmp(got, gWant, 32) != 0) {
    esp_ota_abort(gHandle);
    return 6;
  }
  esp_err_t e = esp_ota_end(gHandle);         // also validates the image header / checksum
  if (e == ESP_ERR_OTA_VALIDATE_FAILED) return 6;
  if (e != ESP_OK) return 5;
  if (esp_ota_set_boot_partition(gPart) != ESP_OK) return 5;
  return 0;
}

void abort() {
  if (!gActive) return;
  esp_ota_abort(gHandle);
  mbedtls_sha256_free(&gSha);
  gActive = false;
}

bool active() { return gActive; }
uint32_t received() { return gReceived; }
uint32_t size() { return gSize; }

void bootCheck() {
  esp_ota_img_states_t st;
  const esp_partition_t* running = esp_ota_get_running_partition();
  gPending = running && esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
  if (gPending) Serial.printf("# new firmware on trial: confirming after %d s of normal running\n", OTA_CONFIRM_AFTER_MS / 1000);
}

void confirmLoop(bool healthy) {
  if (!gPending || !healthy || millis() < OTA_CONFIRM_AFTER_MS) return;
  if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) Serial.println("# new firmware confirmed");
  gPending = false;
}

bool pendingVerify() { return gPending; }

}  // namespace ota
