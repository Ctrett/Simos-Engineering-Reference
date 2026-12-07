// Demand-driven UDS 0x22 poll scheduler (spec/architecture.md "Data flow", protocol.md "Rules").
// Plain C++, no Arduino dependency: unit tested on the host (test/run_tests.sh).
//
// - Subscribers (gauges over ESP-NOW, the phone over BLE LIVE, the hub's own needs) say which channels
//   they want and at what rate. Derived channels are expanded to their sources (channels_gen.h DERIVED).
// - Active set = union of live subscriptions (+ rpm always). With no subscriber, every channel the car can
//   read is polled at its default rate x idleScale.
// - Wanted rate of a channel = max of its subscribers' rates (rate 0 = "car default").
// - Each request takes the most overdue channels first (score = time since last request x wanted Hz),
//   up to maxDids per request; nearly-due channels ride along to fill the request.
// - One request in flight, minGapMs between requests, timeoutMs per request (extended by NRC 0x78).
// - NRC 0x31 on a multi-DID request: its DIDs become "suspect" and are retried one per request.
//   A DID that gets 0x31 on its own dropAfterNrc times in a row is dropped (never polled again).
// - NRC 0x13/0x14 (length / response too long) on a multi-DID request halves the DIDs per request.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "channels_gen.h"

namespace halo {

struct PollValue {
  uint16_t channel;
  float value;
};

class PollScheduler {
 public:
  static constexpr int MAX_READS = 64;
  static constexpr int MAX_SUBSCRIBERS = 16;
  static constexpr int MAX_DIDS = 16;

  struct Config {
    uint32_t minGapMs = 15;            // between the starts of two requests (and never two in flight)
    uint32_t timeoutMs = 400;          // no reply -> give up on the request
    uint32_t pendingTimeoutMs = 2000;  // after NRC 0x78 (response pending)
    uint32_t subscriptionTtlMs = 5000; // gauge subscriptions expire unless refreshed
    uint32_t noEcuAfterMs = 5000;      // no reply for this long ->
    uint32_t noEcuGapMs = 2000;        //   only one request per noEcuGapMs (car off: don't keep it awake)
    uint8_t dropAfterNrc = 3;          // NRC 0x31 on a lone DID this many times in a row -> dropped
    float idleScale = 0.25f;           // no subscriber: default rates x this
    float packThreshold = 0.85f;       // once a request goes out, channels at least this overdue join it
    uint16_t alwaysChannel = CH_RPM;   // always polled while anything is subscribed
  };

  struct Stats {
    uint32_t requests = 0, replies = 0, timeouts = 0, nrcs = 0, dropped = 0, lastNrc = 0;
  };

  PollScheduler(const EcuRead* reads, int nReads, int maxDids, const Config& cfg);
  PollScheduler(const EcuRead* reads, int nReads, int maxDids) : PollScheduler(reads, nReads, maxDids, Config()) {}

  // ---- subscriptions ----
  // rateHz 0 = use each channel's car default. ttlMs 0 = subscriptionTtlMs; UINT32_MAX = never expires.
  // Calling again with the same id replaces that subscriber's list. n == 0 removes it.
  // Channels the car can't read (GPS, unknown ids) are ignored. Returns false if the table is full.
  // background: the hub's own needs (alert channels, M-Gauge frames). Their channels are always polled,
  // but they don't count as a subscriber, so with only background subscribers the rest of the car's
  // channels are still polled at the idle rate.
  bool subscribe(uint32_t id, float rateHz, const uint16_t* channels, int n, uint32_t now, uint32_t ttlMs = 0,
                 bool background = false);
  void unsubscribe(uint32_t id);
  int subscriberCount(uint32_t now);   // live foreground subscribers

  // ---- request cycle ----
  // Builds the next UDS request (0x22 + DIDs) into buf if one is due; returns its length or 0.
  // The request counts as sent; call requestNotSent() if the transport refused it.
  size_t nextRequest(uint32_t now, uint8_t* buf, size_t cap);
  void requestNotSent();
  // Feed every UDS reply from the ECU. Decoded values go to out (up to cap); returns how many.
  int handleResponse(const uint8_t* d, size_t n, uint32_t now, PollValue* out, int cap);
  // Call often: handles request timeouts.
  void tick(uint32_t now);

  // ---- introspection ----
  bool awaiting() const { return awaiting_; }
  uint32_t lastReplyAt() const { return lastReplyAt_; }
  bool everReplied() const { return everReplied_; }
  const Stats& stats() const { return stats_; }
  int maxDidsNow() const { return maxDidsNow_; }
  float wantedHz(uint16_t channel, uint32_t now);   // 0 = not polled
  bool isSupported(uint16_t channel) const;
  bool isPolled(uint16_t channel, uint32_t now) { return wantedHz(channel, now) > 0; }
  int readIndex(uint16_t channel) const;
  int readIndexByDid(uint16_t did) const;
  const Config& config() const { return cfg_; }
  void setIdleScale(float s) { cfg_.idleScale = s; }

  // Decodes the raw big-endian bytes of one DID value (len 1..4, signed or not) and converts it.
  static float decode(const EcuRead& r, const uint8_t* p);

 private:
  struct ReadState {
    uint32_t lastReq = 0;
    bool everReq = false;
    bool supported = true;
    bool suspect = false;
    uint8_t nrcCount = 0;
    float hz = 0;
  };
  struct Sub {
    bool used = false;
    uint32_t id = 0;
    float rateHz = 0;
    uint32_t seenAt = 0;
    uint32_t ttl = 0;
    uint64_t mask = 0;
    bool background = false;
  };

  void recompute(uint32_t now);
  void expire(uint32_t now);
  void addChannel(uint64_t& mask, uint16_t ch) const;
  float score(int i, uint32_t now) const;
  void rejectCurrent();

  const EcuRead* reads_;
  int n_;
  int maxDids_;
  int maxDidsNow_;
  Config cfg_;
  ReadState st_[MAX_READS];
  Sub subs_[MAX_SUBSCRIBERS];

  bool awaiting_ = false;
  uint32_t sentAt_ = 0, deadline_ = 0;
  bool anySent_ = false;
  uint32_t lastReplyAt_ = 0;
  bool everReplied_ = false;
  int8_t cur_[MAX_DIDS];
  uint32_t curPrevReq_[MAX_DIDS];
  bool curPrevEver_[MAX_DIDS];
  int curN_ = 0;
  Stats stats_;
};

}  // namespace halo
