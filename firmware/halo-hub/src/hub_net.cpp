#include "hub_net.h"

#include <Preferences.h>
#include <esp_random.h>

#include "config.h"
#include "radio.h"

using namespace halo;

namespace net {
namespace {

uint8_t gMe[3];
uint32_t gNetwork = 0;
uint8_t gSeq = 0;
uint32_t gPaired[MAX_PAIRED];
int gPairedN = 0;
bool gPairOpen = false;
uint32_t gPairUntil = 0;
uint32_t gLastHelloAt = 0, gLastOfferAt = 0;

proto::Header header(uint32_t network) {
  proto::Header h;
  h.network = network;
  memcpy(h.sender, gMe, 3);
  h.seq = gSeq++;
  return h;
}

void savePaired() {
  uint8_t b[MAX_PAIRED * 3];
  for (int i = 0; i < gPairedN; i++) proto::idBytes(gPaired[i], b + i * 3);
  Preferences p;
  if (p.begin("halo", false)) {
    p.putBytes("paired", b, gPairedN * 3);
    p.end();
  }
}

bool isPaired(uint32_t id) {
  for (int i = 0; i < gPairedN; i++)
    if (gPaired[i] == id) return true;
  return false;
}

void addPaired(uint32_t id, const char* how) {
  if (isPaired(id)) return;
  if (gPairedN >= MAX_PAIRED) {           // full: forget the oldest
    memmove(gPaired, gPaired + 1, sizeof(gPaired[0]) * (MAX_PAIRED - 1));
    gPairedN--;
  }
  gPaired[gPairedN++] = id;
  savePaired();
  Serial.printf("# gauge %06lX paired (%s), %d paired\n", (unsigned long)id, how, gPairedN);
}

void sendHello() {
  proto::Hello h;
  h.kind = proto::KIND_HUB;
  h.caps = proto::CAP_CAN;
  h.role = proto::ROLE_HUB;
  h.fw = (FW_MAJOR << 8) | FW_MINOR;
  h.batteryMv = helloBatteryMv();
  strlcpy(h.name, helloName(), sizeof(h.name));
  uint8_t b[proto::MAX_PACKET];
  size_t n = proto::encodeHello(b, sizeof b, header(gNetwork), h);
  if (n) radio::send(b, n);
}

void sendOffer() {
  uint8_t b[32];
  // header network 0: an unpaired gauge only listens to PAIR/HELLO, and the offer carries the id
  size_t n = proto::encodePairOffer(b, sizeof b, header(0), gNetwork, pairingSecondsLeft());
  if (n) radio::send(b, n);
}

void handle(const radio::Rx& r) {
  proto::Header h;
  if (!proto::readHeader(r.d, r.len, h)) return;
  if (memcmp(h.sender, gMe, 3) == 0) return;
  uint32_t sender = proto::idOf(h.sender);
  const uint8_t* p = r.d + proto::HEADER_SIZE;
  size_t n = r.len - proto::HEADER_SIZE;

  if (h.type == proto::PAIR) {
    uint32_t net;
    if (n != 4 || !proto::decodePairJoin(p, n, net)) return;      // 5 bytes = another hub's offer
    if (net != gNetwork || (h.network != 0 && h.network != gNetwork)) return;
    if (gPairOpen) addPaired(sender, "join");
    return;
  }
  if (h.network != gNetwork) return;      // another car (or an unpaired device)

  switch (h.type) {
    case proto::HELLO: {
      proto::Hello hello;
      if (proto::decodeHello(p, n, hello) && hello.kind == proto::KIND_GAUGE) addPaired(sender, "has our network id");
      break;
    }
    case proto::SUBSCRIBE: {
      static proto::Subscribe s;          // 240 bytes: keep it off the loop task stack
      if (!proto::decodeSubscribe(p, n, s)) break;
      addPaired(sender, "has our network id");
      onSubscribe(sender, s);
      break;
    }
    case proto::EVENT: {
      proto::Event e;
      if (proto::decodeEvent(p, n, e)) onEvent(sender, e);
      break;
    }
    default: break;                       // DATA/GPS/FILE/ACK/CHANNEL: not for the hub
  }
}

}  // namespace

void begin() {
  const uint8_t* mac = radio::mac();
  memcpy(gMe, mac + 3, 3);
  Preferences p;
  p.begin("halo", false);
  gNetwork = p.getUInt("net", 0);
  if (!gNetwork) {
    while (!gNetwork) gNetwork = esp_random();   // created once, kept for life
    p.putUInt("net", gNetwork);
    Serial.printf("# new network id %08lX\n", (unsigned long)gNetwork);
  }
  uint8_t b[MAX_PAIRED * 3];
  size_t got = p.getBytes("paired", b, sizeof b);
  p.end();
  gPairedN = 0;
  for (size_t i = 0; i + 3 <= got && gPairedN < MAX_PAIRED; i += 3) gPaired[gPairedN++] = proto::idOf(b + i);
  if (gPairedN == 0) openPairing(PAIR_WINDOW_BOOT_S);
}

void loop() {
  uint32_t now = millis();
  radio::Rx r;
  for (int i = 0; i < 8 && radio::receive(r); i++) handle(r);
  if (gPairOpen && (int32_t)(now - gPairUntil) >= 0) {
    gPairOpen = false;
    Serial.println("# pairing closed");
  }
  if (now - gLastHelloAt >= HELLO_INTERVAL_MS) {
    gLastHelloAt = now;
    sendHello();
  }
  if (gPairOpen && now - gLastOfferAt >= PAIR_OFFER_INTERVAL_MS) {
    gLastOfferAt = now;
    sendOffer();
  }
}

uint32_t myId() { return proto::idOf(gMe); }
uint32_t networkId() { return gNetwork; }
int pairedCount() { return gPairedN; }
uint32_t pairedId(int i) { return i >= 0 && i < gPairedN ? gPaired[i] : 0; }

void forgetPaired() {
  gPairedN = 0;
  savePaired();
}

void openPairing(uint8_t seconds) {
  gPairOpen = seconds > 0;
  gPairUntil = millis() + seconds * 1000UL;
  gLastOfferAt = 0;
  if (gPairOpen) {
    Serial.printf("# pairing open for %u s (network %08lX)\n", seconds, (unsigned long)gNetwork);
    sendOffer();
  } else {
    Serial.println("# pairing closed");
  }
}

bool pairingOpen() { return gPairOpen; }

uint8_t pairingSecondsLeft() {
  if (!gPairOpen) return 0;
  int32_t ms = (int32_t)(gPairUntil - millis());
  return ms <= 0 ? 0 : (uint8_t)((ms + 999) / 1000 > 255 ? 255 : (ms + 999) / 1000);
}

void sendData(const proto::Value* v, size_t n) {
  uint8_t b[proto::MAX_PACKET];
  while (n) {
    size_t written = 0;
    size_t len = proto::encodeData(b, sizeof b, header(gNetwork), v, n, &written);
    if (!len || !written) return;
    radio::send(b, len);
    v += written;
    n -= written;
  }
}

void sendEvent(const proto::Event& e) {
  uint8_t b[32];
  size_t n = proto::encodeEvent(b, sizeof b, header(gNetwork), e);
  if (n) radio::send(b, n);
}

}  // namespace net
