// Halo protocol v2 wire format (spec/protocol.md section 1). Plain C++, no Arduino dependency,
// so it is unit tested on the host (test/run_tests.sh).
//
// All encoders write into a caller buffer and return the number of bytes written (0 = did not fit).
// All decoders take the payload that follows the 12-byte header and return false on a short/bad payload.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace halo {
namespace proto {

constexpr uint8_t VERSION = 2;
constexpr size_t HEADER_SIZE = 12;
constexpr size_t MAX_PACKET = 250;
constexpr size_t MAX_DATA_VALUES = (MAX_PACKET - HEADER_SIZE - 1) / 6;           // 39
constexpr size_t MAX_SUBSCRIBE_CHANNELS = (MAX_PACKET - HEADER_SIZE - 2) / 2;    // 118
constexpr size_t NAME_LEN = 16;

enum Type : uint8_t { DATA = 1, HELLO = 2, SUBSCRIBE = 3, EVENT = 4, GPS = 5, FILE = 6, ACK = 7, PAIR = 8, CHANNEL = 9 };
enum Kind : uint8_t { KIND_HUB = 1, KIND_GAUGE = 2 };
enum Caps : uint8_t { CAP_GPS = 1, CAP_SD = 2, CAP_IMU = 4, CAP_CAN = 8, CAP_A0 = 16 };
enum Role : uint8_t { ROLE_NONE = 0, ROLE_HUB = 1, ROLE_LEADER = 2, ROLE_FOLLOWER = 3 };
enum EventType : uint8_t { EV_PAGE = 1, EV_ALERT = 2, EV_ALERT_ACK = 3, EV_SHIFT = 4, EV_MARK = 5, EV_PERF = 6, EV_LAP = 7 };

// ---- little-endian helpers ----
inline void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
inline void putF(uint8_t* p, float f) { uint32_t v; memcpy(&v, &f, 4); put32(p, v); }
inline uint16_t get16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t get32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline float getF(const uint8_t* p) { uint32_t v = get32(p); float f; memcpy(&f, &v, 4); return f; }

// 3-byte device id <-> uint32 (0x00AABBCC, the same order as the bytes on the wire)
inline uint32_t idOf(const uint8_t id[3]) { return ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | id[2]; }
inline void idBytes(uint32_t id, uint8_t out[3]) { out[0] = (uint8_t)(id >> 16); out[1] = (uint8_t)(id >> 8); out[2] = (uint8_t)id; }

// ---- header ----
struct Header {
  uint8_t type = 0;
  uint32_t network = 0;
  uint8_t sender[3] = {0, 0, 0};
  uint8_t seq = 0;
};

size_t writeHeader(uint8_t* buf, size_t cap, const Header& h);
bool readHeader(const uint8_t* buf, size_t len, Header& out);

// ---- DATA (also the BLE `live` payload, which is DATA without the header) ----
struct Value {
  uint16_t channel;
  float value;
};
// Writes count + pairs. n is clamped to MAX_DATA_VALUES and to what fits in cap; *written (optional)
// returns how many values went in.
size_t encodeDataPayload(uint8_t* buf, size_t cap, const Value* v, size_t n, size_t* written = nullptr);
size_t encodeData(uint8_t* buf, size_t cap, const Header& h, const Value* v, size_t n, size_t* written = nullptr);
// Fills up to cap values; returns false if the payload is shorter than its count says.
bool decodeData(const uint8_t* p, size_t len, Value* out, size_t cap, size_t& n);

// ---- HELLO ----
struct Hello {
  uint8_t kind = 0;
  uint8_t caps = 0;
  uint8_t role = 0;
  uint16_t fw = 0;           // major << 8 | minor
  uint16_t batteryMv = 0;
  char name[NAME_LEN + 1] = {0};
};
constexpr size_t HELLO_PAYLOAD = 7 + NAME_LEN;   // 23
size_t encodeHello(uint8_t* buf, size_t cap, const Header& h, const Hello& hello);
bool decodeHello(const uint8_t* p, size_t len, Hello& out);

// ---- SUBSCRIBE ----
struct Subscribe {
  uint8_t rateHz = 0;
  uint8_t count = 0;
  uint16_t channels[MAX_SUBSCRIBE_CHANNELS] = {0};
};
size_t encodeSubscribe(uint8_t* buf, size_t cap, const Header& h, uint8_t rateHz, const uint16_t* ch, size_t n);
bool decodeSubscribe(const uint8_t* p, size_t len, Subscribe& out);

// ---- EVENT ----
struct Event {
  uint8_t type = 0;
  uint16_t channel = 0;      // ALERT, ALERT_ACK
  uint8_t level = 0;         // ALERT (0 clear, 1 warn, 2 crit), SHIFT (0..4)
  uint8_t group = 0, page = 0;   // PAGE
  uint8_t run = 0;           // PERF
  uint16_t lap = 0;          // LAP
  uint32_t timeMs = 0;       // PERF, LAP
  uint16_t trapKmh10 = 0;    // PERF
  uint8_t best = 0;          // LAP
};
// Size of the argument for a given event type (-1 = unknown type).
int eventArgSize(uint8_t type);
size_t encodeEventPayload(uint8_t* buf, size_t cap, const Event& e);
size_t encodeEvent(uint8_t* buf, size_t cap, const Header& h, const Event& e);
bool decodeEvent(const uint8_t* p, size_t len, Event& out);

// ---- PAIR ----
// offer (hub): new network id + seconds left. join (gauge): network id.
size_t encodePairOffer(uint8_t* buf, size_t cap, const Header& h, uint32_t network, uint8_t expiresS);
bool decodePairOffer(const uint8_t* p, size_t len, uint32_t& network, uint8_t& expiresS);
bool decodePairJoin(const uint8_t* p, size_t len, uint32_t& network);

}  // namespace proto
}  // namespace halo
