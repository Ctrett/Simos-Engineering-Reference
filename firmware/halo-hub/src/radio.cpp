#include "radio.h"

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <freertos/queue.h>

#include <atomic>

namespace radio {
namespace {

const uint8_t kBroadcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
bool gOk = false;
uint8_t gChannel = 1;
uint8_t gMac[6] = {0};
QueueHandle_t gRxQueue = nullptr;
std::atomic<int> gTxPending{0};
std::atomic<uint32_t> gSendFailures{0};

void onSent(const esp_now_send_info_t*, esp_now_send_status_t) { gTxPending--; }

void onRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
  if (!gRxQueue || len < 4 || len > 250 || data[0] != 'H' || data[1] != 'L') return;   // Halo packets only
  Rx r;
  memcpy(r.mac, info->src_addr, 6);
  r.len = (uint8_t)len;
  memcpy(r.d, data, len);
  xQueueSend(gRxQueue, &r, 0);
}

void setChannel(uint8_t ch) { esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE); }

bool rawSend(const uint8_t* d, size_t n) {
  if (!gOk) return false;
  if (esp_now_send(kBroadcast, d, n) != ESP_OK) {
    gSendFailures++;
    return false;
  }
  gTxPending++;
  return true;
}

// wait until the radio has actually sent what was queued (before switching channel)
void waitTxDone() {
  uint32_t t0 = millis();
  while (gTxPending > 0 && millis() - t0 < 20) delayMicroseconds(100);
  gTxPending = 0;
}

}  // namespace

bool begin(uint8_t channel) {
  gChannel = channel;
  if (!gRxQueue) gRxQueue = xQueueCreate(24, sizeof(Rx));
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_promiscuous(true);              // allows setting the channel without an AP
  setChannel(channel);
  esp_wifi_set_promiscuous(false);
  esp_wifi_get_mac(WIFI_IF_STA, gMac);
  if (esp_now_init() != ESP_OK) return false;
  esp_now_register_send_cb(onSent);
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, kBroadcast, 6);
  peer.channel = 0;                            // whatever channel the radio is on
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;
  gOk = esp_now_add_peer(&peer) == ESP_OK;
  return gOk;
}

void end() {
  if (gOk) esp_now_deinit();
  gOk = false;
  WiFi.mode(WIFI_OFF);
}

bool ok() { return gOk; }
const uint8_t* mac() { return gMac; }
uint32_t sendFailures() { return gSendFailures; }

bool send(const uint8_t* d, size_t n) { return rawSend(d, n); }

bool receive(Rx& out) { return gRxQueue && xQueueReceive(gRxQueue, &out, 0) == pdTRUE; }

void sendWegmBurst(const uint8_t (*pkts)[20], int n, bool sweep) {
  if (!gOk) return;
  if (!sweep) {
    for (int i = 0; i < n; i++) {
      rawSend(pkts[i], 20);
      delayMicroseconds(300);                  // don't overrun the Wi-Fi TX queue
    }
    return;
  }
  for (uint8_t ch = 1; ch <= 13; ch++) {
    setChannel(ch);
    for (int i = 0; i < n; i++) {
      rawSend(pkts[i], 20);
      delayMicroseconds(300);
    }
    waitTxDone();
  }
  setChannel(gChannel);
}

}  // namespace radio
