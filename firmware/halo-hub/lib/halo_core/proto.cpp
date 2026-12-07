#include "proto.h"

namespace halo {
namespace proto {

size_t writeHeader(uint8_t* b, size_t cap, const Header& h) {
  if (cap < HEADER_SIZE) return 0;
  b[0] = 'H';
  b[1] = 'L';
  b[2] = VERSION;
  b[3] = h.type;
  put32(b + 4, h.network);
  memcpy(b + 8, h.sender, 3);
  b[11] = h.seq;
  return HEADER_SIZE;
}

bool readHeader(const uint8_t* b, size_t len, Header& h) {
  if (len < HEADER_SIZE || len > MAX_PACKET || b[0] != 'H' || b[1] != 'L' || b[2] != VERSION) return false;
  h.type = b[3];
  h.network = get32(b + 4);
  memcpy(h.sender, b + 8, 3);
  h.seq = b[11];
  return true;
}

// ---- DATA ----
size_t encodeDataPayload(uint8_t* b, size_t cap, const Value* v, size_t n, size_t* written) {
  if (written) *written = 0;
  if (cap < 1) return 0;
  if (n > MAX_DATA_VALUES) n = MAX_DATA_VALUES;
  if (n > (cap - 1) / 6) n = (cap - 1) / 6;
  b[0] = (uint8_t)n;
  for (size_t i = 0; i < n; i++) {
    put16(b + 1 + i * 6, v[i].channel);
    putF(b + 3 + i * 6, v[i].value);
  }
  if (written) *written = n;
  return 1 + n * 6;
}

size_t encodeData(uint8_t* b, size_t cap, const Header& h0, const Value* v, size_t n, size_t* written) {
  Header h = h0;
  h.type = DATA;
  size_t o = writeHeader(b, cap, h);
  if (!o) return 0;
  size_t room = cap - o;
  if (room > MAX_PACKET - HEADER_SIZE) room = MAX_PACKET - HEADER_SIZE;
  size_t p = encodeDataPayload(b + o, room, v, n, written);
  return p ? o + p : 0;
}

bool decodeData(const uint8_t* p, size_t len, Value* out, size_t cap, size_t& n) {
  n = 0;
  if (len < 1) return false;
  size_t count = p[0];
  if (count > MAX_DATA_VALUES || len < 1 + count * 6) return false;
  for (size_t i = 0; i < count && n < cap; i++) {
    out[n].channel = get16(p + 1 + i * 6);
    out[n].value = getF(p + 3 + i * 6);
    n++;
  }
  return true;
}

// ---- HELLO ----
size_t encodeHello(uint8_t* b, size_t cap, const Header& h0, const Hello& x) {
  Header h = h0;
  h.type = HELLO;
  if (cap < HEADER_SIZE + HELLO_PAYLOAD) return 0;
  size_t o = writeHeader(b, cap, h);
  uint8_t* p = b + o;
  p[0] = x.kind;
  p[1] = x.caps;
  p[2] = x.role;
  put16(p + 3, x.fw);
  put16(p + 5, x.batteryMv);
  memset(p + 7, 0, NAME_LEN);
  size_t nl = strnlen(x.name, NAME_LEN);
  memcpy(p + 7, x.name, nl);
  return o + HELLO_PAYLOAD;
}

bool decodeHello(const uint8_t* p, size_t len, Hello& x) {
  if (len < HELLO_PAYLOAD) return false;
  x.kind = p[0];
  x.caps = p[1];
  x.role = p[2];
  x.fw = get16(p + 3);
  x.batteryMv = get16(p + 5);
  memcpy(x.name, p + 7, NAME_LEN);
  x.name[NAME_LEN] = 0;
  return true;
}

// ---- SUBSCRIBE ----
size_t encodeSubscribe(uint8_t* b, size_t cap, const Header& h0, uint8_t rateHz, const uint16_t* ch, size_t n) {
  Header h = h0;
  h.type = SUBSCRIBE;
  if (n > MAX_SUBSCRIBE_CHANNELS || cap < HEADER_SIZE + 2 + n * 2) return 0;
  size_t o = writeHeader(b, cap, h);
  b[o] = rateHz;
  b[o + 1] = (uint8_t)n;
  for (size_t i = 0; i < n; i++) put16(b + o + 2 + i * 2, ch[i]);
  return o + 2 + n * 2;
}

bool decodeSubscribe(const uint8_t* p, size_t len, Subscribe& s) {
  if (len < 2) return false;
  size_t count = p[1];
  if (count > MAX_SUBSCRIBE_CHANNELS || len < 2 + count * 2) return false;
  s.rateHz = p[0];
  s.count = (uint8_t)count;
  for (size_t i = 0; i < count; i++) s.channels[i] = get16(p + 2 + i * 2);
  return true;
}

// ---- EVENT ----
int eventArgSize(uint8_t type) {
  switch (type) {
    case EV_PAGE: return 2;
    case EV_ALERT: return 3;
    case EV_ALERT_ACK: return 2;
    case EV_SHIFT: return 1;
    case EV_MARK: return 0;
    case EV_PERF: return 7;
    case EV_LAP: return 7;
    default: return -1;
  }
}

size_t encodeEventPayload(uint8_t* b, size_t cap, const Event& e) {
  int a = eventArgSize(e.type);
  if (a < 0 || cap < (size_t)(1 + a)) return 0;
  b[0] = e.type;
  uint8_t* p = b + 1;
  switch (e.type) {
    case EV_PAGE: p[0] = e.group; p[1] = e.page; break;
    case EV_ALERT: put16(p, e.channel); p[2] = e.level; break;
    case EV_ALERT_ACK: put16(p, e.channel); break;
    case EV_SHIFT: p[0] = e.level; break;
    case EV_PERF: p[0] = e.run; put32(p + 1, e.timeMs); put16(p + 5, e.trapKmh10); break;
    case EV_LAP: put16(p, e.lap); put32(p + 2, e.timeMs); p[6] = e.best; break;
    default: break;
  }
  return 1 + (size_t)a;
}

size_t encodeEvent(uint8_t* b, size_t cap, const Header& h0, const Event& e) {
  Header h = h0;
  h.type = EVENT;
  size_t o = writeHeader(b, cap, h);
  if (!o) return 0;
  size_t p = encodeEventPayload(b + o, cap - o, e);
  return p ? o + p : 0;
}

bool decodeEvent(const uint8_t* b, size_t len, Event& e) {
  if (len < 1) return false;
  int a = eventArgSize(b[0]);
  if (a < 0 || len < (size_t)(1 + a)) return false;
  e = Event();
  e.type = b[0];
  const uint8_t* p = b + 1;
  switch (e.type) {
    case EV_PAGE: e.group = p[0]; e.page = p[1]; break;
    case EV_ALERT: e.channel = get16(p); e.level = p[2]; break;
    case EV_ALERT_ACK: e.channel = get16(p); break;
    case EV_SHIFT: e.level = p[0]; break;
    case EV_PERF: e.run = p[0]; e.timeMs = get32(p + 1); e.trapKmh10 = get16(p + 5); break;
    case EV_LAP: e.lap = get16(p); e.timeMs = get32(p + 2); e.best = p[6]; break;
    default: break;
  }
  return true;
}

// ---- PAIR ----
size_t encodePairOffer(uint8_t* b, size_t cap, const Header& h0, uint32_t network, uint8_t expiresS) {
  Header h = h0;
  h.type = PAIR;
  if (cap < HEADER_SIZE + 5) return 0;
  size_t o = writeHeader(b, cap, h);
  put32(b + o, network);
  b[o + 4] = expiresS;
  return o + 5;
}

bool decodePairOffer(const uint8_t* p, size_t len, uint32_t& network, uint8_t& expiresS) {
  if (len < 5) return false;
  network = get32(p);
  expiresS = p[4];
  return true;
}

bool decodePairJoin(const uint8_t* p, size_t len, uint32_t& network) {
  if (len < 4) return false;
  network = get32(p);
  return true;
}

}  // namespace proto
}  // namespace halo
