#include "net.h"
#include <LittleFS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "config.h"
#include "gps.h"
#include "perf.h"
#include "proto.h"
#include "settings.h"
#include "values.h"

using namespace proto;

namespace net {
void (*onPage)(uint8_t, uint8_t) = nullptr;
void (*onAlert)(uint16_t, uint8_t) = nullptr;
void (*onAlertAck)(uint16_t) = nullptr;
void (*onShift)(uint8_t) = nullptr;
void (*onMark)() = nullptr;
void (*onFileReceived)(const char*) = nullptr;

namespace {
const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
struct Rx { uint8_t len; uint8_t d[MAX_PACKET]; };
QueueHandle_t rxQ = nullptr;

uint8_t me[3];
uint8_t caps = 0;
uint32_t network = 0;
uint8_t seq = 0;
uint32_t dataPackets = 0;
uint32_t hubSeenAt = 0, hubId = 0;
Peer peerList[MAX_PEERS];
int peerCount = 0;
Preferences prefs;

// pairing
uint32_t offerNet = 0, offerUntil = 0;

// subscription
uint16_t subCh[64];
int subN = 0;
uint8_t subRate = 20;
bool subDirty = true;
uint32_t lastSubAt = 0, lastHelloAt = 0, lastGpsSeq = 0, lastLeaderDataAt = 0;

// incoming file
File rxFile;
char rxPath[64];
uint8_t rxTransfer = 0;
uint32_t rxGot = 0, rxTotal = 0;

// outgoing relay
File txFile;
char txRemote[64];
uint8_t txTarget[3], txTransfer = 0;
uint32_t txOffset = 0, txTotal = 0, txSentAt = 0;
int txRetries = 0, txState = -2;   // -2 idle, -1 failed, 0..100 progress, 101 done
uint16_t txChunk = 0;

void onRecv(const esp_now_recv_info_t*, const uint8_t* data, int len) {
  if (len < HEADER || len > MAX_PACKET || data[0] != 'H' || data[1] != 'L') return;
  Rx r;
  r.len = len;
  memcpy(r.d, data, len);
  xQueueSend(rxQ, &r, 0);
}

void send(uint8_t type, const uint8_t* payload, int n, uint32_t net = UINT32_MAX) {
  uint8_t b[MAX_PACKET];
  Header h{type, net == UINT32_MAX ? network : net, {me[0], me[1], me[2]}, seq++};
  int o = writeHeader(b, h);
  if (n > MAX_PACKET - o) return;
  memcpy(b + o, payload, n);
  esp_now_send(BCAST, b, o + n);
}

Peer* peerFor(uint32_t id) {
  for (int i = 0; i < peerCount; i++)
    if (peerList[i].id == id) return &peerList[i];
  if (peerCount < MAX_PEERS) {
    peerList[peerCount] = Peer();
    peerList[peerCount].id = id;
    return &peerList[peerCount++];
  }
  // replace the stalest
  int old = 0;
  for (int i = 1; i < peerCount; i++)
    if (peerList[i].seenAt < peerList[old].seenAt) old = i;
  peerList[old] = Peer();
  peerList[old].id = id;
  return &peerList[old];
}

bool leaderCandidate(uint8_t c) { return (c & CAP_GPS) && (c & CAP_SD); }

void handleData(const uint8_t* p, int n) {
  if (n < 1) return;
  int count = p[0];
  if (1 + count * 6 > n) return;
  bool ecu = false;
  for (int i = 0; i < count; i++) {
    uint16_t ch = get16(p + 1 + i * 6);
    float v = getF(p + 3 + i * 6);
    // local sensors win over the network copy
    if ((ch == halo::CH_G_LAT || ch == halo::CH_G_LONG) && (caps & CAP_IMU)) continue;
    if (ch >= 0x3000 && ch < 0x3010 && gps::fix().valid) continue;
    values::set(ch, v);
    if (ch < 0x2000) ecu = true;
  }
  if (ecu) values::markEcu();
  dataPackets++;
}

void handleGps(const uint8_t* p, int n) {
  if (n < 30 || gps::fix().valid) return;     // our own GPS wins
  values::set(halo::CH_GPS_LAT, getD(p));
  values::set(halo::CH_GPS_LON, getD(p + 8));
  values::set(halo::CH_GPS_SPEED, getF(p + 16));
  values::set(halo::CH_GPS_COURSE, getF(p + 20));
  values::set(halo::CH_GPS_SATS, p[24]);
}

void sendAck(const uint8_t to[3], uint8_t transfer, uint32_t offset, uint8_t status) {
  uint8_t a[9];
  memcpy(a, to, 3);
  a[3] = transfer;
  put32(a + 4, offset);
  a[8] = status;
  send(ACK, a, 9);
}

void handleFile(const Header& h, const uint8_t* p, int n) {
  if (n < 13 || memcmp(p, me, 3) != 0) return;
  uint8_t transfer = p[3];
  uint32_t offset = get32(p + 4), total = get32(p + 8);
  uint8_t plen = p[12];
  if (13 + plen > n || plen >= sizeof rxPath) return;
  const uint8_t* data = p + 13 + plen;
  int dlen = n - 13 - plen;
  if (offset == 0) {
    if (rxFile) rxFile.close();
    memcpy(rxPath, p + 13, plen);
    rxPath[plen] = 0;
    if (strncmp(rxPath, "/cfg/", 5) != 0 || strstr(rxPath, "..")) {   // only config files over the air
      sendAck(h.sender, transfer, 0, 3);
      return;
    }
    rxFile = LittleFS.open("/cfg/.rx", "w");
    rxTransfer = transfer;
    rxGot = 0;
    rxTotal = total;
    if (!rxFile) {
      sendAck(h.sender, transfer, 0, 2);
      return;
    }
  }
  if (transfer != rxTransfer || !rxFile) {
    sendAck(h.sender, transfer, rxGot, 1);
    return;
  }
  if (offset == rxGot && dlen > 0) {
    if (rxFile.write(data, dlen) != (size_t)dlen) {
      rxFile.close();
      sendAck(h.sender, transfer, rxGot, 2);
      return;
    }
    rxGot += dlen;
  }
  sendAck(h.sender, transfer, rxGot, offset <= rxGot ? 0 : 1);   // ACK carries the next expected offset
  if (rxGot >= rxTotal) {
    rxFile.close();
    LittleFS.remove(rxPath);
    LittleFS.rename("/cfg/.rx", rxPath);
    if (onFileReceived) onFileReceived(rxPath);
  }
}

void relaySendChunk() {
  uint8_t b[MAX_PACKET - HEADER];
  memcpy(b, txTarget, 3);
  b[3] = txTransfer;
  put32(b + 4, txOffset);
  put32(b + 8, txTotal);
  uint8_t plen = strlen(txRemote);
  b[12] = plen;
  memcpy(b + 13, txRemote, plen);
  int room = sizeof b - 13 - plen;
  txFile.seek(txOffset);
  int n = txFile.read(b + 13 + plen, room);
  if (n < 0) n = 0;
  txChunk = n;
  send(FILE_CHUNK, b, 13 + plen + n);
  txSentAt = millis();
}

void handleAck(const uint8_t* p, int n) {
  if (n < 9 || memcmp(p, me, 3) != 0 || txState < 0 || txState > 100) return;
  if (p[3] != txTransfer) return;
  uint32_t next = get32(p + 4);
  if (p[8] >= 2) {   // storage full / error
    txState = -1;
    txFile.close();
    return;
  }
  if (next > txOffset || (next == txOffset && p[8] == 1)) {
    txOffset = next;
    txRetries = 0;
    if (txOffset >= txTotal) {
      txState = 101;
      txFile.close();
      return;
    }
    txState = txOffset * 100 / txTotal;
    relaySendChunk();
  }
}

void handlePacket(const Rx& r) {
  Header h;
  if (!readHeader(r.d, r.len, h)) return;
  if (memcmp(h.sender, me, 3) == 0) return;
  const uint8_t* p = r.d + HEADER;
  int n = r.len - HEADER;
  uint32_t sender = idOf(h.sender);

  if (h.type == PAIR) {
    // hub offer: new network id, seconds left
    if (n >= 5 && h.network == 0 && get32(p) != network) {
      offerNet = get32(p);
      offerUntil = millis() + p[4] * 1000UL;
    }
    return;
  }
  if (h.type == HELLO && n >= 23) {
    if (h.network != network && h.network != 0) return;
    Peer* pe = peerFor(sender);
    pe->kind = p[0];
    pe->caps = p[1];
    pe->role = p[2];
    pe->fw = get16(p + 3);
    memcpy(pe->name, p + 7, 16);
    pe->name[16] = 0;
    pe->seenAt = millis();
    if (pe->kind == KIND_HUB && h.network == network && network) {
      hubSeenAt = millis();
      hubId = sender;
    }
    return;
  }
  if (!network || h.network != network) return;   // everything else only from our car

  switch (h.type) {
    case DATA: handleData(p, n); break;
    case GPS: handleGps(p, n); break;
    case SUBSCRIBE: break;   // for the hub
    case EVENT:
      if (n < 1) break;
      switch (p[0]) {
        case EV_PAGE:
          if (n >= 3 && onPage) onPage(p[1], p[2]);
          break;
        case EV_ALERT:
          if (n >= 4 && onAlert) onAlert(get16(p + 1), p[3]);
          break;
        case EV_ALERT_ACK:
          if (n >= 3 && onAlertAck) onAlertAck(get16(p + 1));
          break;
        case EV_SHIFT:
          if (n >= 2 && onShift) onShift(p[1]);
          break;
        case EV_MARK:
          if (onMark) onMark();
          break;
      }
      break;
    case FILE_CHUNK: handleFile(h, p, n); break;
    case ACK: handleAck(p, n); break;
    case CHANNEL:
      if (n >= 1 && p[0] >= 1 && p[0] <= 13) esp_wifi_set_channel(p[0], WIFI_SECOND_CHAN_NONE);
      break;
  }
}

void sendHello() {
  uint8_t p[23] = {0};
  p[0] = KIND_GAUGE;
  p[1] = caps;
  p[2] = isLeader() ? ROLE_LEADER : ROLE_FOLLOWER;
  put16(p + 3, (FW_VERSION_MAJOR << 8) | FW_VERSION_MINOR);
  put16(p + 5, 0);
  strncpy((char*)p + 7, settings::get().name, 16);
  send(HELLO, p, sizeof p);
}

void sendSubscribe() {
  uint8_t p[2 + 2 * 64];
  p[0] = subRate;
  p[1] = subN;
  for (int i = 0; i < subN; i++) put16(p + 2 + i * 2, subCh[i]);
  send(SUBSCRIBE, p, 2 + subN * 2);
}

void sendGpsFix(const gps::Fix& f) {
  uint8_t p[30];
  putD(p, f.lat);
  putD(p + 8, f.lon);
  putF(p + 16, f.speedKmh);
  putF(p + 20, f.course);
  p[24] = f.sats;
  p[25] = f.valid ? 1 : 0;
  put32(p + 26, (uint32_t)(f.tod * 1000.0));
  send(GPS, p, sizeof p);
}
}  // namespace

void begin(uint8_t localCaps) {
  caps = localCaps;
  rxQ = xQueueCreate(24, sizeof(Rx));
  prefs.begin("halonet", false);
  network = prefs.getUInt("net", 0);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  uint8_t mac[6];
  WiFi.macAddress(mac);
  memcpy(me, mac + 3, 3);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(HALO_WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    return;
  }
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BCAST, 6);
  peer.channel = 0;
  peer.encrypt = false;
  esp_now_add_peer(&peer);
  Serial.printf("halo net: id %06lX network %08lX\n", (unsigned long)myId(), (unsigned long)network);
}

void loop() {
  Rx r;
  while (rxQ && xQueueReceive(rxQ, &r, 0) == pdTRUE) handlePacket(r);
  uint32_t now = millis();
  if (now - lastHelloAt >= 2000) {
    lastHelloAt = now;
    sendHello();
  }
  if (network && (subDirty || now - lastSubAt >= 2000)) {
    subDirty = false;
    lastSubAt = now;
    sendSubscribe();
  }
  if (network && isLeader()) {
    const gps::Fix& f = gps::fix();
    if (f.seq != lastGpsSeq) {
      lastGpsSeq = f.seq;
      if (f.valid) sendGpsFix(f);
    }
    // share timing so followers can show lap/perf screens without their own GPS
    if (now - lastLeaderDataAt >= 100) {
      lastLeaderDataAt = now;
      uint16_t ch[3] = {halo::CH_LAP_TIME, halo::CH_LAP_DELTA, halo::CH_PERF_ELAPSED};
      float v[3] = {perf::lapRunning() ? perf::lapCurrent() : NAN, perf::lapDelta(),
                    perf::state() == perf::State::Running ? perf::elapsed() : NAN};
      sendData(ch, v, 3);
    }
  }
  if (txState >= 0 && txState <= 100 && now - txSentAt > 250) {
    if (++txRetries > 12) {
      txState = -1;
      txFile.close();
    } else {
      relaySendChunk();
    }
  }
}

uint32_t myId() { return idOf(me); }
uint32_t networkId() { return network; }
bool pairOffered() { return offerNet && millis() < offerUntil; }
void acceptPair() {
  if (!pairOffered()) return;
  network = offerNet;
  offerNet = 0;
  prefs.putUInt("net", network);
  uint8_t p[4];
  put32(p, network);
  send(PAIR, p, 4, 0);
  subDirty = true;
}
void forgetPair() {
  network = 0;
  prefs.putUInt("net", 0);
}

bool isLeader() {
  uint8_t r = settings::get().role;
  if (r == 1) return true;
  if (r == 2) return false;
  if (!leaderCandidate(caps)) return false;
  for (int i = 0; i < peerCount; i++) {
    const Peer& p = peerList[i];
    if (p.kind != KIND_GAUGE || millis() - p.seenAt > 6000) continue;
    if (p.role == ROLE_LEADER && !leaderCandidate(p.caps)) return false;   // forced leader elsewhere
    if (leaderCandidate(p.caps) && p.id < myId()) return false;
  }
  return true;
}
uint8_t role() { return isLeader() ? ROLE_LEADER : ROLE_FOLLOWER; }
int peers(const Peer** list) {
  *list = peerList;
  return peerCount;
}
uint32_t packets() { return dataPackets; }
bool hubSeen() { return hubSeenAt && millis() - hubSeenAt < 5000; }

void subscribe(const uint16_t* ch, int n, uint8_t rateHz) {
  n = min(n, 64);
  bool same = n == subN && rateHz == subRate && !memcmp(ch, subCh, n * 2);
  if (same) return;
  memcpy(subCh, ch, n * 2);
  subN = n;
  subRate = rateHz;
  subDirty = true;
}

void sendEvent(uint8_t ev, const uint8_t* arg, int len) {
  uint8_t p[32];
  p[0] = ev;
  len = min(len, 31);
  if (len) memcpy(p + 1, arg, len);
  send(EVENT, p, 1 + len);
}

void sendData(const uint16_t* ch, const float* v, int n) {
  uint8_t p[1 + 6 * MAX_DATA_VALUES];
  n = min(n, MAX_DATA_VALUES);
  p[0] = n;
  for (int i = 0; i < n; i++) {
    put16(p + 1 + i * 6, ch[i]);
    putF(p + 3 + i * 6, v[i]);
  }
  send(DATA, p, 1 + n * 6);
}

bool relayStart(uint32_t target, const char* localPath, const char* remotePath) {
  if (txState >= 0 && txState <= 100) return false;
  if (txFile) txFile.close();
  txFile = LittleFS.open(localPath, "r");
  if (!txFile) return false;
  txTarget[0] = target >> 16;
  txTarget[1] = target >> 8;
  txTarget[2] = target;
  strlcpy(txRemote, remotePath, sizeof txRemote);
  txTotal = txFile.size();
  txOffset = 0;
  txTransfer++;
  txRetries = 0;
  txState = 0;
  relaySendChunk();
  return true;
}
int relayProgress() { return txState; }
}  // namespace net
