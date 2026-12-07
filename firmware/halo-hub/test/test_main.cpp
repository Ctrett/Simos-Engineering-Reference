// Host unit tests for the hub's portable core (lib/halo_core). Run: test/run_tests.sh
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "alerts.h"
#include "channels_gen.h"
#include "demo_ecu.h"
#include "maxx.h"
#include "proto.h"
#include "scheduler.h"

using namespace halo;

static int gFails = 0, gChecks = 0;
#define CHECK(c)                                                    \
  do {                                                              \
    gChecks++;                                                      \
    if (!(c)) {                                                     \
      gFails++;                                                     \
      printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);         \
    }                                                               \
  } while (0)
#define CHECK_NEAR(a, b, tol) CHECK(fabs((double)(a) - (double)(b)) <= (tol))
#define TEST(name) static void name()
#define RUN(name)                \
  do {                           \
    int before = gFails;         \
    name();                      \
    printf("%s %s\n", gFails == before ? "ok  " : "FAIL", #name); \
  } while (0)

// ---------------------------------------------------------------- proto

static proto::Header hdr(uint8_t type = 0) {
  proto::Header h;
  h.type = type;
  h.network = 0x8F21A0C4;
  h.sender[0] = 0x3A;
  h.sender[1] = 0x41;
  h.sender[2] = 0xF2;
  h.seq = 7;
  return h;
}

TEST(proto_header_roundtrip) {
  uint8_t b[proto::MAX_PACKET];
  CHECK(proto::writeHeader(b, sizeof b, hdr(proto::HELLO)) == 12);
  const uint8_t expect[12] = {'H', 'L', 2, 2, 0xC4, 0xA0, 0x21, 0x8F, 0x3A, 0x41, 0xF2, 7};
  CHECK(memcmp(b, expect, 12) == 0);
  proto::Header h;
  CHECK(proto::readHeader(b, 12, h));
  CHECK(h.type == proto::HELLO && h.network == 0x8F21A0C4 && h.seq == 7);
  CHECK(proto::idOf(h.sender) == 0x3A41F2);
  CHECK(!proto::readHeader(b, 11, h));          // short
  b[2] = 1;
  CHECK(!proto::readHeader(b, 12, h));          // wrong version
  b[2] = 2;
  b[0] = 'X';
  CHECK(!proto::readHeader(b, 12, h));          // wrong magic
  CHECK(proto::writeHeader(b, 11, hdr()) == 0); // no room
  uint8_t id[3];
  proto::idBytes(0x123456, id);
  CHECK(id[0] == 0x12 && id[1] == 0x34 && id[2] == 0x56);
}

TEST(proto_data_roundtrip) {
  uint8_t b[proto::MAX_PACKET];
  proto::Value v[3] = {{CH_RPM, 1.0f}, {CH_MAP, 123.5f}, {CH_OIL_TEMP, NAN}};
  size_t written = 0;
  size_t len = proto::encodeData(b, sizeof b, hdr(), v, 3, &written);
  CHECK(len == 12 + 1 + 3 * 6);
  CHECK(written == 3);
  CHECK(b[3] == proto::DATA);
  CHECK(b[12] == 3);
  const uint8_t first[6] = {0x01, 0x00, 0x00, 0x00, 0x80, 0x3F};   // ch 1, 1.0f little-endian
  CHECK(memcmp(b + 13, first, 6) == 0);
  proto::Value out[8];
  size_t n = 0;
  CHECK(proto::decodeData(b + 12, len - 12, out, 8, n));
  CHECK(n == 3);
  CHECK(out[0].channel == CH_RPM && out[0].value == 1.0f);
  CHECK(out[1].channel == CH_MAP && out[1].value == 123.5f);
  CHECK(out[2].channel == CH_OIL_TEMP && isnan(out[2].value));
  CHECK(!proto::decodeData(b + 12, len - 13, out, 8, n));   // truncated
  CHECK(!proto::decodeData(b + 12, 0, out, 8, n));
}

TEST(proto_data_max_39) {
  uint8_t b[300];
  proto::Value v[50];
  for (int i = 0; i < 50; i++) v[i] = {(uint16_t)(i + 1), (float)i};
  size_t written = 0;
  size_t len = proto::encodeData(b, sizeof b, hdr(), v, 50, &written);
  CHECK(written == 39);
  CHECK(len == 12 + 1 + 39 * 6);
  CHECK(len <= proto::MAX_PACKET);
  // live payload into a small BLE buffer: as many as fit
  len = proto::encodeDataPayload(b, 20, v, 50, &written);
  CHECK(written == 3 && len == 19);
  // a count above 39 is invalid
  b[0] = 40;
  proto::Value out[50];
  size_t n;
  CHECK(!proto::decodeData(b, 241, out, 50, n));
}

TEST(proto_subscribe_roundtrip) {
  uint8_t b[proto::MAX_PACKET];
  const uint16_t ch[4] = {CH_BOOST, CH_RPM, CH_OIL_TEMP, CH_GEAR};
  size_t len = proto::encodeSubscribe(b, sizeof b, hdr(), 30, ch, 4);
  CHECK(len == 12 + 2 + 8);
  CHECK(b[3] == proto::SUBSCRIBE && b[12] == 30 && b[13] == 4);
  CHECK(b[14] == 0x01 && b[15] == 0x20);          // 0x2001 little-endian
  proto::Subscribe s;
  CHECK(proto::decodeSubscribe(b + 12, len - 12, s));
  CHECK(s.rateHz == 30 && s.count == 4);
  CHECK(s.channels[0] == CH_BOOST && s.channels[3] == CH_GEAR);
  CHECK(!proto::decodeSubscribe(b + 12, len - 13, s));   // truncated
  CHECK(!proto::decodeSubscribe(b + 12, 1, s));
  uint16_t many[200] = {0};
  CHECK(proto::encodeSubscribe(b, sizeof b, hdr(), 0, many, 119) == 0);   // too many
  CHECK(proto::encodeSubscribe(b, sizeof b, hdr(), 0, many, 118) == proto::MAX_PACKET);
  // empty list is valid
  len = proto::encodeSubscribe(b, sizeof b, hdr(), 0, ch, 0);
  CHECK(proto::decodeSubscribe(b + 12, len - 12, s) && s.count == 0);
}

TEST(proto_hello_event_pair) {
  uint8_t b[proto::MAX_PACKET];
  proto::Hello h;
  h.kind = proto::KIND_HUB;
  h.caps = proto::CAP_CAN;
  h.role = proto::ROLE_HUB;
  h.fw = 0x0001;
  h.batteryMv = 14100;
  memset(h.name, 'A', sizeof h.name);   // no terminator: encoder must stop at 16
  size_t len = proto::encodeHello(b, sizeof b, hdr(), h);
  CHECK(len == 12 + 23);
  proto::Hello d;
  CHECK(proto::decodeHello(b + 12, len - 12, d));
  CHECK(d.kind == 1 && d.caps == 8 && d.role == 1 && d.fw == 1 && d.batteryMv == 14100);
  CHECK(strcmp(d.name, "AAAAAAAAAAAAAAAA") == 0);
  CHECK(!proto::decodeHello(b + 12, 22, d));

  proto::Event e;
  e.type = proto::EV_ALERT;
  e.channel = CH_OIL_TEMP;
  e.level = 2;
  len = proto::encodeEvent(b, sizeof b, hdr(), e);
  CHECK(len == 12 + 4);
  CHECK(b[12] == 2 && b[13] == 0x0B && b[14] == 0 && b[15] == 2);
  proto::Event f;
  CHECK(proto::decodeEvent(b + 12, 4, f) && f.type == proto::EV_ALERT && f.channel == CH_OIL_TEMP && f.level == 2);
  CHECK(!proto::decodeEvent(b + 12, 3, f));
  e = proto::Event();
  e.type = proto::EV_SHIFT;
  e.level = 4;
  CHECK(proto::encodeEventPayload(b, 8, e) == 2 && b[1] == 4);
  e = proto::Event();
  e.type = proto::EV_LAP;
  e.lap = 3;
  e.timeMs = 98765;
  e.best = 1;
  len = proto::encodeEventPayload(b, 8, e);
  CHECK(len == 8 && proto::decodeEvent(b, len, f) && f.lap == 3 && f.timeMs == 98765 && f.best == 1);
  b[0] = 99;
  CHECK(!proto::decodeEvent(b, 8, f));

  len = proto::encodePairOffer(b, sizeof b, hdr(), 0xDEADBEEF, 42);
  CHECK(len == 17 && b[3] == proto::PAIR);
  uint32_t net;
  uint8_t exp;
  CHECK(proto::decodePairOffer(b + 12, 5, net, exp) && net == 0xDEADBEEF && exp == 42);
  CHECK(proto::decodePairJoin(b + 12, 4, net) && net == 0xDEADBEEF);
  CHECK(!proto::decodePairJoin(b + 12, 3, net));
}

// ---------------------------------------------------------------- scheduler

static int didsIn(const uint8_t* req, size_t len, uint16_t* out) {
  int n = 0;
  for (size_t i = 1; i + 1 < len; i += 2) out[n++] = (uint16_t)((req[i] << 8) | req[i + 1]);
  return n;
}
static uint16_t didOf(uint16_t ch) {
  for (auto& r : SIMOS18_READS)
    if (r.channel == ch) return r.did;
  return 0;
}

TEST(sched_decode) {
  EcuRead ign = SIMOS18_READS[6];   // CH_IGN, signed, x/100
  CHECK(ign.channel == CH_IGN);
  const uint8_t neg[2] = {0xFF, 0x38};   // -200
  CHECK_NEAR(PollScheduler::decode(ign, neg), -2.0, 1e-4);
  EcuRead clt = SIMOS18_READS[9];
  CHECK(clt.channel == CH_COOLANT);
  const uint8_t c[1] = {130};
  CHECK_NEAR(PollScheduler::decode(clt, c), 90.0, 1e-4);
  EcuRead rpm = SIMOS18_READS[0];
  const uint8_t r[2] = {0x5D, 0xC0};     // 24000 / 4
  CHECK_NEAR(PollScheduler::decode(rpm, r), 6000.0, 1e-3);
}

TEST(sched_idle_polls_all_at_low_rate) {
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS);
  CHECK(s.subscriberCount(0) == 0);
  CHECK_NEAR(s.wantedHz(CH_RPM, 0), 20 * 0.25, 1e-6);
  CHECK_NEAR(s.wantedHz(CH_BARO, 0), 0.2 * 0.25, 1e-6);
  uint8_t req[64];
  size_t len = s.nextRequest(1000, req, sizeof req);
  CHECK(len == 1 + 2 * 8);
  CHECK(req[0] == 0x22);
  CHECK(s.awaiting());
  CHECK(s.nextRequest(1001, req, sizeof req) == 0);   // one in flight
}

TEST(sched_union_rates_and_expiry) {
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS);
  const uint16_t a[1] = {CH_BOOST};            // derived: map + baro
  CHECK(s.subscribe(0xA, 30, a, 1, 0));
  CHECK_NEAR(s.wantedHz(CH_MAP, 0), 30, 1e-6);
  CHECK_NEAR(s.wantedHz(CH_BARO, 0), 30, 1e-6);
  CHECK_NEAR(s.wantedHz(CH_RPM, 0), 20, 1e-6);  // always, at its default rate
  CHECK(s.wantedHz(CH_COOLANT, 0) == 0);
  CHECK(s.wantedHz(CH_GPS_SPEED, 0) == 0);
  const uint16_t b[2] = {CH_MAP, CH_COOLANT};
  CHECK(s.subscribe(0xB, 0, b, 2, 1000));       // rate 0 = car defaults
  CHECK_NEAR(s.wantedHz(CH_MAP, 1000), 30, 1e-6);   // max(30, default 20)
  CHECK_NEAR(s.wantedHz(CH_COOLANT, 1000), 1, 1e-6);
  CHECK(s.subscriberCount(1000) == 2);
  // A expires 5 s after its last SUBSCRIBE, B a second later
  CHECK(s.subscriberCount(5000) == 2);
  CHECK(s.subscriberCount(5001) == 1);
  CHECK_NEAR(s.wantedHz(CH_MAP, 5001), 20, 1e-6);
  CHECK(s.wantedHz(CH_BARO, 5001) == 0);
  // refresh keeps B alive
  CHECK(s.subscribe(0xB, 0, b, 2, 5500));
  CHECK(s.subscriberCount(10000) == 1);
  CHECK(s.subscriberCount(10501) == 0);
  CHECK_NEAR(s.wantedHz(CH_BARO, 10501), 0.05, 1e-6);   // back to idle
  // never-expiring subscriber (BLE LIVE) and explicit unsubscribe
  CHECK(s.subscribe(0xB1E, 5, a, 1, 0, UINT32_MAX));
  CHECK(s.subscriberCount(1000000) == 1);
  s.unsubscribe(0xB1E);
  CHECK(s.subscriberCount(1000000) == 0);
  CHECK(s.subscribe(0xA, 5, a, 0, 0));          // empty list = remove
}

TEST(sched_background_subscriber) {
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS);
  const uint16_t hub[1] = {CH_OIL_TEMP};       // e.g. an alert on oil temp
  CHECK(s.subscribe(0xFF000001, 0, hub, 1, 0, UINT32_MAX, true));
  CHECK(s.subscriberCount(0) == 0);            // doesn't count as a gauge
  CHECK_NEAR(s.wantedHz(CH_OIL_TEMP, 0), 1, 1e-6);       // default rate, not idle-scaled
  CHECK_NEAR(s.wantedHz(CH_MAP, 0), 20 * 0.25, 1e-6);    // idle set still polled
  const uint16_t g[1] = {CH_MAP};
  CHECK(s.subscribe(0x123456, 0, g, 1, 0));
  CHECK(s.subscriberCount(0) == 1);
  CHECK_NEAR(s.wantedHz(CH_MAP, 0), 20, 1e-6);
  CHECK_NEAR(s.wantedHz(CH_OIL_TEMP, 0), 1, 1e-6);
  CHECK(s.wantedHz(CH_TORQUE, 0) == 0);        // gauge present: only the union
}

TEST(sched_table_full) {
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS);
  const uint16_t a[1] = {CH_MAP};
  for (int i = 0; i < PollScheduler::MAX_SUBSCRIBERS; i++) CHECK(s.subscribe(100 + i, 0, a, 1, 0));
  CHECK(!s.subscribe(999, 0, a, 1, 0));
  CHECK(s.subscribe(100, 0, a, 1, 0));          // existing id still updates
}

TEST(sched_most_overdue_first_and_gap) {
  PollScheduler::Config cfg;
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, 2, cfg);   // 2 DIDs per request to make choice visible
  const uint16_t ch[3] = {CH_MAP, CH_COOLANT, CH_GEAR};
  s.subscribe(1, 0, ch, 3, 0);
  uint8_t req[32], rsp[64];
  uint16_t dids[8];
  uint32_t t = 0;
  // first two requests cover the four never-polled channels (rpm, map, coolant, gear)
  int seen = 0;
  for (int k = 0; k < 2; k++) {
    size_t len = s.nextRequest(t, req, sizeof req);
    CHECK(len == 5);
    seen += didsIn(req, len, dids);
    size_t rl = demoRespond(SIMOS18_READS, SIMOS18_READ_COUNT, req, len, t / 1000.0f, rsp, sizeof rsp);
    PollValue v[8];
    CHECK(s.handleResponse(rsp, rl, t + 5, v, 8) == 2);
    CHECK(s.nextRequest(t + 5, req, sizeof req) == 0);   // min gap (15 ms) not over yet
    t += 15;
  }
  CHECK(seen == 4);
  // at t=30 nothing is due yet (fastest is 20 Hz = 50 ms)
  CHECK(s.nextRequest(30, req, sizeof req) == 0);
  // at t=60 rpm and map are due (score 1.2), coolant/gear not: request = rpm+map
  size_t len = s.nextRequest(60, req, sizeof req);
  CHECK(len == 5);
  CHECK(didsIn(req, len, dids) == 2);
  CHECK((dids[0] == didOf(CH_RPM) || dids[0] == didOf(CH_MAP)) && (dids[1] == didOf(CH_RPM) || dids[1] == didOf(CH_MAP)));
}

TEST(sched_rates_over_time) {
  // simulate 10 s against the fake ECU with ~10 ms ECU latency, count polls per channel
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS);
  const uint16_t ch[4] = {CH_MAP, CH_COOLANT, CH_IAT, CH_KNOCK_MAX};
  int counts[0x20] = {0};
  uint8_t req[32], rsp[64];
  PollValue v[16];
  for (uint32_t t = 0; t < 10000; t++) {
    if (t % 2000 == 0) s.subscribe(1, 0, ch, 4, t);     // gauge refreshes every 2 s
    s.tick(t);
    size_t len = s.nextRequest(t, req, sizeof req);
    if (len) {
      size_t rl = demoRespond(SIMOS18_READS, SIMOS18_READ_COUNT, req, len, t / 1000.0f, rsp, sizeof rsp);
      int n = s.handleResponse(rsp, rl, t + 10, v, 16);
      for (int i = 0; i < n; i++) {
        if (v[i].channel < 0x20) counts[v[i].channel]++;
        float want = demoValue(v[i].channel, t / 1000.0f);
        if (fabsf(v[i].value - want) > 0.51f) printf("    ch %04x got %f want %f\n", v[i].channel, v[i].value, want);
        CHECK_NEAR(v[i].value, want, 0.51);   // coolant has 1 C steps, IAT 0.75 C
      }
    }
  }
  CHECK(counts[CH_RPM] >= 190 && counts[CH_RPM] <= 210);     // 20 Hz
  CHECK(counts[CH_MAP] >= 190 && counts[CH_MAP] <= 210);     // 20 Hz
  CHECK(counts[CH_KNOCK1] >= 95 && counts[CH_KNOCK1] <= 105); // 10 Hz (via knock_max)
  CHECK(counts[CH_IAT] >= 20 && counts[CH_IAT] <= 24);       // 2 Hz (+ ride-along when nearly due)
  CHECK(counts[CH_COOLANT] >= 10 && counts[CH_COOLANT] <= 12); // 1 Hz
  CHECK(counts[CH_TORQUE] == 0);                             // not subscribed
  CHECK(s.stats().timeouts == 0);
}

TEST(sched_fast_rate_is_bus_limited) {
  // one channel at 255 Hz: the hub polls as fast as min gap allows (1000/15 ~ 66/s)
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS);
  const uint16_t ch[1] = {CH_MAP};
  uint8_t req[32], rsp[64];
  PollValue v[16];
  int maps = 0;
  for (uint32_t t = 0; t < 1000; t++) {
    if (t % 2000 == 0) s.subscribe(1, 255, ch, 1, t);
    size_t len = s.nextRequest(t, req, sizeof req);
    if (!len) continue;
    size_t rl = demoRespond(SIMOS18_READS, SIMOS18_READ_COUNT, req, len, 0, rsp, sizeof rsp);
    int n = s.handleResponse(rsp, rl, t + 3, v, 16);
    for (int i = 0; i < n; i++) maps += v[i].channel == CH_MAP;
  }
  CHECK(maps >= 60 && maps <= 67);
}

TEST(sched_timeout_and_pending) {
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS);
  uint8_t req[32];
  CHECK(s.nextRequest(0, req, sizeof req));
  s.tick(399);
  CHECK(s.awaiting());
  const uint8_t pending[3] = {0x7F, 0x22, 0x78};
  PollValue v[8];
  CHECK(s.handleResponse(pending, 3, 300, v, 8) == 0);
  s.tick(2299);
  CHECK(s.awaiting());                          // extended to 300 + 2000
  s.tick(2300);
  CHECK(!s.awaiting());
  CHECK(s.stats().timeouts == 1);
  // ECU never answered: back off to one request per 2 s (counted from the previous request)
  CHECK(s.nextRequest(2300, req, sizeof req) > 0);
  s.tick(2700);
  CHECK(!s.awaiting());
  CHECK(s.nextRequest(4299, req, sizeof req) == 0);
  CHECK(s.nextRequest(4300, req, sizeof req) > 0);
}

TEST(sched_request_not_sent) {
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS);
  uint8_t req[32], req2[32];
  size_t a = s.nextRequest(0, req, sizeof req);
  s.requestNotSent();
  CHECK(!s.awaiting());
  CHECK(s.stats().requests == 0);
  size_t b = s.nextRequest(2000, req2, sizeof req2);
  CHECK(a == b && memcmp(req, req2, a) == 0);   // same channels again (they were never asked)
}

TEST(sched_nrc31_drops_bad_did) {
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS);
  const uint16_t bad = didOf(CH_TORQUE);
  const uint16_t all[SIMOS18_READ_COUNT] = {0};
  (void)all;
  uint16_t ch[SIMOS18_READ_COUNT];
  for (int i = 0; i < SIMOS18_READ_COUNT; i++) ch[i] = SIMOS18_READS[i].channel;
  uint8_t req[32], rsp[64];
  PollValue v[16];
  int torqueAlone = 0;
  bool gotOthers[0x20] = {false};
  for (uint32_t t = 0; t < 20000; t++) {
    if (t % 2000 == 0) s.subscribe(1, 0, ch, SIMOS18_READ_COUNT, t);
    s.tick(t);
    size_t len = s.nextRequest(t, req, sizeof req);
    if (!len) continue;
    uint16_t dids[8];
    int nd = didsIn(req, len, dids);
    if (nd == 1 && dids[0] == bad) torqueAlone++;
    size_t rl = demoRespond(SIMOS18_READS, SIMOS18_READ_COUNT, req, len, t / 1000.0f, rsp, sizeof rsp, bad);
    int n = s.handleResponse(rsp, rl, t + 8, v, 16);
    for (int i = 0; i < n; i++)
      if (v[i].channel < 0x20) gotOthers[v[i].channel] = true;
  }
  CHECK(!s.isSupported(CH_TORQUE));
  CHECK(s.isSupported(CH_MAP));
  CHECK(torqueAlone == 3);                      // dropped after 3 lone NRC 0x31
  CHECK(s.stats().dropped == 1);
  for (auto& r : SIMOS18_READS)
    if (r.channel != CH_TORQUE && r.channel < 0x20) CHECK(gotOthers[r.channel]);
  CHECK(s.wantedHz(CH_TORQUE, 20000) == 0);
}

TEST(sched_nrc_too_long_halves_request) {
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, SIMOS18_MAX_DIDS);
  uint8_t req[32];
  CHECK(s.nextRequest(0, req, sizeof req) == 17);
  const uint8_t tooLong[3] = {0x7F, 0x22, 0x14};
  PollValue v[8];
  s.handleResponse(tooLong, 3, 10, v, 8);
  CHECK(!s.awaiting());
  CHECK(s.maxDidsNow() == 4);
  CHECK(s.nextRequest(100, req, sizeof req) == 9);
  // NRC for another service is ignored
  const uint8_t other[3] = {0x7F, 0x10, 0x31};
  s.handleResponse(other, 3, 110, v, 8);
  CHECK(s.awaiting());
}

TEST(sched_partial_and_stale_reply) {
  PollScheduler s(SIMOS18_READS, SIMOS18_READ_COUNT, 2);
  const uint16_t ch[1] = {CH_MAP};
  s.subscribe(1, 0, ch, 1, 0);
  uint8_t req[32];
  size_t len = s.nextRequest(0, req, sizeof req);   // rpm + map
  CHECK(len == 5);
  // ECU answers only rpm (left map out): request done, map becomes suspect -> polled alone next
  const uint8_t part[5] = {0x62, 0xF4, 0x0C, 0x0B, 0xB8};
  PollValue v[8];
  CHECK(s.handleResponse(part, 5, 5, v, 8) == 1);
  CHECK(v[0].channel == CH_RPM && v[0].value == 750);
  CHECK(!s.awaiting());
  // rpm and map are equally overdue at t=100: rpm goes (suspects never ride along), map is next, alone
  len = s.nextRequest(100, req, sizeof req);
  uint16_t dids[4];
  CHECK(didsIn(req, len, dids) == 1 && dids[0] == didOf(CH_RPM));
  CHECK(s.handleResponse(part, 5, 105, v, 8) == 1);
  len = s.nextRequest(150, req, sizeof req);
  CHECK(didsIn(req, len, dids) == 1 && dids[0] == didOf(CH_MAP));
  // a stale reply (to an older request) is decoded but doesn't end the current one
  CHECK(s.handleResponse(part, 5, 110, v, 8) == 1);
  CHECK(s.awaiting());
}

// ---------------------------------------------------------------- alerts / shift

TEST(alerts_high_low_hysteresis_ack) {
  AlertEngine a;
  CHECK(a.add({CH_OIL_TEMP, 120, 130}));
  CHECK(a.add({CH_BATT, 12.0f, 11.5f}));        // low limit
  CHECK(!a.add({CH_OIL_TEMP, 1, 2}));           // duplicate
  CHECK(!a.add({CH_MAP, NAN, NAN}));
  uint8_t lv = 9;
  CHECK(a.update(CH_OIL_TEMP, 110, &lv) == -1);
  CHECK(a.update(CH_OIL_TEMP, 120, &lv) == 0 && lv == 1);
  CHECK(a.update(CH_OIL_TEMP, 131, &lv) == 0 && lv == 2);
  CHECK(a.update(CH_OIL_TEMP, 129, &lv) == -1);   // hysteresis 1.5 (1 % of 0..150)
  CHECK(a.update(CH_OIL_TEMP, 128, &lv) == 0 && lv == 1);
  a.ack(CH_OIL_TEMP);
  CHECK(a.acked(0));
  CHECK(a.update(CH_OIL_TEMP, 119, &lv) == -1);
  CHECK(a.update(CH_OIL_TEMP, 118, &lv) == 0 && lv == 0);
  CHECK(!a.acked(0));
  CHECK(a.update(CH_OIL_TEMP, NAN, &lv) == -1);
  CHECK(a.update(CH_BATT, 12.5f, &lv) == -1);
  CHECK(a.update(CH_BATT, 11.9f, &lv) == 1 && lv == 1);
  CHECK(a.update(CH_BATT, 11.4f, &lv) == 1 && lv == 2);
  CHECK(a.update(CH_BATT, 11.55f, &lv) == -1);    // still within 0.1 hysteresis of 11.5
  CHECK(a.update(CH_BATT, 12.05f, &lv) == 1 && lv == 1);   // past crit + hyst, within warn + hyst
  CHECK(a.update(CH_BATT, 12.2f, &lv) == 1 && lv == 0);
  // warn only
  AlertEngine b;
  CHECK(b.add({CH_COOLANT, 105, NAN}));
  CHECK(b.update(CH_COOLANT, 106, &lv) == 0 && lv == 1);
}

TEST(shift_levels) {
  ShiftLight s;
  const float rpm[4] = {6000, 5800, 6200, 6400};   // unsorted on purpose
  s.set(rpm, 4);
  CHECK(s.threshold(0) == 5800);
  CHECK(!s.update(5000));
  CHECK(s.update(5850) && s.level() == 1);
  CHECK(s.update(6050) && s.level() == 2);
  CHECK(s.update(6250) && s.level() == 3);
  CHECK(s.update(6400) && s.level() == 4);
  CHECK(!s.update(6380));                          // hysteresis 50 rpm
  CHECK(s.update(6340) && s.level() == 3);
  CHECK(s.update(NAN) && s.level() == 0);
  const float two[2] = {6000, 6500};
  s.set(two, 2);
  CHECK(s.update(6100) && s.level() == 1);
  CHECK(s.update(6600) && s.level() == 4);         // last stage always flashes
  s.set(nullptr, 0);
  CHECK(!s.update(7000) && s.level() == 0);
}

// ---------------------------------------------------------------- M-Gauge frames

static float fakeGet(uint16_t ch, void*) {
  switch (ch) {
    case CH_RPM: return 3000;
    case CH_LAMBDA: return 1.0f;
    case CH_KNOCK2: return -1.5f;
    case CH_IGN: return -2.5f;
    default: return NAN;
  }
}

TEST(maxx_frames) {
  MaxxFrame f[MAXX_MAX_FRAMES];
  int n = buildMaxxFrames(fakeGet, nullptr, f);
  CHECK(n == 10);
  CHECK(f[0].id == 0x520 && f[0].d[0] == 0xB8 && f[0].d[1] == 0x0B);   // 3000
  CHECK(f[0].d[6] == 0xE8 && f[0].d[7] == 0x03);                       // lambda 1000
  CHECK(f[1].id == 0x521 && f[1].d[4] == 0xE7 && f[1].d[5] == 0xFF);   // -25
  CHECK(f[4].id == 0x528 && f[4].d[2] == 15 && f[4].d[6] == 2);        // knock 1.5 deg, cyl 2
  uint8_t p[WEGM_PACKET];
  encodeWegm(f[0], p);
  const uint8_t head[12] = {'W', 'E', 'G', 'M', 1, 1, 8, 0, 0x20, 0x05, 0, 0};
  CHECK(memcmp(p, head, 12) == 0 && p[12] == 0xB8);
  uint16_t ch[32];
  CHECK(maxxChannels(ch, 32) == 21);
}

int main() {
  RUN(proto_header_roundtrip);
  RUN(proto_data_roundtrip);
  RUN(proto_data_max_39);
  RUN(proto_subscribe_roundtrip);
  RUN(proto_hello_event_pair);
  RUN(sched_decode);
  RUN(sched_idle_polls_all_at_low_rate);
  RUN(sched_union_rates_and_expiry);
  RUN(sched_background_subscriber);
  RUN(sched_table_full);
  RUN(sched_most_overdue_first_and_gap);
  RUN(sched_rates_over_time);
  RUN(sched_fast_rate_is_bus_limited);
  RUN(sched_timeout_and_pending);
  RUN(sched_request_not_sent);
  RUN(sched_nrc31_drops_bad_did);
  RUN(sched_nrc_too_long_halves_request);
  RUN(sched_partial_and_stale_reply);
  RUN(alerts_high_low_hysteresis_ack);
  RUN(shift_levels);
  RUN(maxx_frames);
  printf("\n%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
