// ESP-NOW link to the hub and the other gauges (protocol v2).
#pragma once
#include <Arduino.h>

namespace net {
struct Peer {
  uint32_t id = 0;
  uint8_t kind = 0, caps = 0, role = 0;
  uint16_t fw = 0;
  char name[17] = "";
  uint32_t seenAt = 0;
};
constexpr int MAX_PEERS = 8;

void begin(uint8_t localCaps);
void loop();
uint32_t myId();
uint32_t networkId();             // 0 = not paired
bool pairOffered();               // a hub is offering pairing and we're not paired (or it's a different car)
void acceptPair();
void forgetPair();
bool isLeader();
uint8_t role();
int peers(const Peer** list);     // returns count
uint32_t packets();               // DATA packets received
bool hubSeen();                   // HELLO from our hub in the last 5 s

void subscribe(const uint16_t* ch, int n, uint8_t rateHz);   // channels the current screen needs
void sendEvent(uint8_t ev, const uint8_t* arg, int len);
void sendData(const uint16_t* ch, const float* v, int n);    // leader re-broadcast (A0 mode, IMU/lap values)

// file relay to another device over ESP-NOW (leader); path must exist in LittleFS
bool relayStart(uint32_t target, const char* localPath, const char* remotePath);
int relayProgress();              // 0..100, -1 failed, 101 done, -2 idle

// callbacks set by main
extern void (*onPage)(uint8_t group, uint8_t page);
extern void (*onAlert)(uint16_t ch, uint8_t level);
extern void (*onAlertAck)(uint16_t ch);
extern void (*onShift)(uint8_t level);
extern void (*onMark)();
extern void (*onFileReceived)(const char* path);
}  // namespace net
