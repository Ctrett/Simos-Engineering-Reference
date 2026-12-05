// ESP-NOW sniffer. Listens in WiFi promiscuous mode on channels 1-13, picks out
// ESP-NOW frames (802.11 action frames, category 127, Espressif OUI 18:FE:34,
// type 4) and prints them as one line each:
//   t=<ms> ch=<n> src=<mac> dst=<mac> len=<n> data=<hex>
// Hops channels until it hears ESP-NOW, then stays on that channel.
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>

struct Pkt {
  uint32_t t;
  uint8_t ch;
  uint8_t src[6], dst[6];
  uint8_t len;
  uint8_t data[250];
};

static QueueHandle_t q;
static volatile bool locked = false;
static volatile uint32_t lastSeen = 0;
static uint8_t channel = 1;

static void IRAM_ATTR onPkt(void* buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  auto* p = (wifi_promiscuous_pkt_t*)buf;
  const uint8_t* f = p->payload;
  int n = p->rx_ctrl.sig_len;
  if (n < 24 + 15 || f[0] != 0xD0) return;             // action frame
  const uint8_t* a = f + 24;
  // category 127 (vendor), OUI 18:FE:34, 4 random bytes, then vendor IE
  if (a[0] != 0x7F || a[1] != 0x18 || a[2] != 0xFE || a[3] != 0x34) return;
  const uint8_t* ie = a + 8;                           // element id 0xDD
  if (ie[0] != 0xDD || ie[2] != 0x18 || ie[3] != 0xFE || ie[4] != 0x34 || ie[5] != 0x04) return;
  int len = ie[1] - 5;                                 // OUI(3)+type(1)+version(1)
  if (len <= 0 || len > 250 || ie + 7 + len > f + n) return;
  Pkt k;
  k.t = millis();
  k.ch = p->rx_ctrl.channel;
  memcpy(k.dst, f + 4, 6);
  memcpy(k.src, f + 10, 6);
  k.len = len;
  memcpy(k.data, ie + 7, len);
  xQueueSendFromISR(q, &k, nullptr);
}

static void printMac(const uint8_t* m) {
  Serial.printf("%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  q = xQueueCreate(64, sizeof(Pkt));
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_promiscuous(true);
  wifi_promiscuous_filter_t flt = {.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT};
  esp_wifi_set_promiscuous_filter(&flt);
  esp_wifi_set_promiscuous_rx_cb(onPkt);
  esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
  Serial.println("# ESP-NOW sniffer ready, hopping channels 1-13");
}

void loop() {
  Pkt k;
  while (xQueueReceive(q, &k, 0) == pdTRUE) {
    if (!locked) {
      locked = true;
      Serial.printf("# heard ESP-NOW, staying on channel %u\n", k.ch);
    }
    lastSeen = k.t;
    Serial.printf("t=%lu ch=%u src=", (unsigned long)k.t, k.ch);
    printMac(k.src);
    Serial.print(" dst=");
    printMac(k.dst);
    Serial.printf(" len=%u data=", k.len);
    for (int i = 0; i < k.len; i++) Serial.printf("%02X", k.data[i]);
    Serial.println();
  }
  static uint32_t lastHop = 0;
  uint32_t now = millis();
  if (locked && now - lastSeen > 10000) {
    locked = false;
    Serial.println("# lost ESP-NOW, hopping again");
  }
  if (!locked && now - lastHop > 300) {
    lastHop = now;
    channel = channel % 13 + 1;
    esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
  }
  delay(2);
}
