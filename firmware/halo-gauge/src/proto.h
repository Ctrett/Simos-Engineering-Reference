// Halo protocol v2 wire format (spec/protocol.md). Plain C++, no Arduino dependency.
#pragma once
#include <stdint.h>
#include <string.h>

namespace proto {
constexpr uint8_t VERSION = 2;
constexpr int HEADER = 12;
constexpr int MAX_PACKET = 250;
constexpr int MAX_DATA_VALUES = (MAX_PACKET - HEADER - 1) / 6;   // 39

enum Type : uint8_t { DATA = 1, HELLO = 2, SUBSCRIBE = 3, EVENT = 4, GPS = 5, FILE_CHUNK = 6, ACK = 7, PAIR = 8, CHANNEL = 9 };
enum Kind : uint8_t { KIND_HUB = 1, KIND_GAUGE = 2 };
enum Caps : uint8_t { CAP_GPS = 1, CAP_SD = 2, CAP_IMU = 4, CAP_CAN = 8, CAP_A0 = 16 };
enum Role : uint8_t { ROLE_NONE = 0, ROLE_HUB = 1, ROLE_LEADER = 2, ROLE_FOLLOWER = 3 };
enum Event : uint8_t { EV_PAGE = 1, EV_ALERT = 2, EV_ALERT_ACK = 3, EV_SHIFT = 4, EV_MARK = 5, EV_PERF = 6, EV_LAP = 7 };

struct Header {
  uint8_t type;
  uint32_t network;
  uint8_t sender[3];
  uint8_t seq;
};

inline void put16(uint8_t* p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
inline void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> (8 * i); }
inline void putF(uint8_t* p, float f) { uint32_t v; memcpy(&v, &f, 4); put32(p, v); }
inline void putD(uint8_t* p, double d) { uint64_t v; memcpy(&v, &d, 8); for (int i = 0; i < 8; i++) p[i] = v >> (8 * i); }
inline uint16_t get16(const uint8_t* p) { return p[0] | (p[1] << 8); }
inline uint32_t get32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
inline float getF(const uint8_t* p) { uint32_t v = get32(p); float f; memcpy(&f, &v, 4); return f; }
inline double getD(const uint8_t* p) { uint64_t v = 0; for (int i = 7; i >= 0; i--) v = (v << 8) | p[i]; double d; memcpy(&d, &v, 8); return d; }

inline int writeHeader(uint8_t* b, const Header& h) {
  b[0] = 'H'; b[1] = 'L'; b[2] = VERSION; b[3] = h.type;
  put32(b + 4, h.network);
  memcpy(b + 8, h.sender, 3);
  b[11] = h.seq;
  return HEADER;
}
inline bool readHeader(const uint8_t* b, int len, Header& h) {
  if (len < HEADER || b[0] != 'H' || b[1] != 'L' || b[2] != VERSION) return false;
  h.type = b[3];
  h.network = get32(b + 4);
  memcpy(h.sender, b + 8, 3);
  h.seq = b[11];
  return true;
}
inline uint32_t idOf(const uint8_t id[3]) { return (id[0] << 16) | (id[1] << 8) | id[2]; }
}  // namespace proto
