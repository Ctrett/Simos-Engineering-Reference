#include "scheduler.h"

namespace halo {

namespace {
inline bool elapsed(uint32_t now, uint32_t since, uint32_t ms) { return (uint32_t)(now - since) >= ms; }
}  // namespace

PollScheduler::PollScheduler(const EcuRead* reads, int nReads, int maxDids, const Config& cfg)
    : reads_(reads), n_(nReads > MAX_READS ? MAX_READS : nReads), cfg_(cfg) {
  if (maxDids < 1) maxDids = 1;
  if (maxDids > MAX_DIDS) maxDids = MAX_DIDS;
  maxDids_ = maxDidsNow_ = maxDids;
  for (int i = 0; i < MAX_DIDS; i++) {
    cur_[i] = -1;
    curPrevReq_[i] = 0;
    curPrevEver_[i] = false;
  }
}

int PollScheduler::readIndex(uint16_t channel) const {
  for (int i = 0; i < n_; i++)
    if (reads_[i].channel == channel) return i;
  return -1;
}

int PollScheduler::readIndexByDid(uint16_t did) const {
  for (int i = 0; i < n_; i++)
    if (reads_[i].did == did) return i;
  return -1;
}

bool PollScheduler::isSupported(uint16_t channel) const {
  int i = readIndex(channel);
  return i >= 0 && st_[i].supported;
}

float PollScheduler::decode(const EcuRead& r, const uint8_t* p) {
  uint8_t len = r.len < 1 ? 1 : (r.len > 4 ? 4 : r.len);
  uint32_t u = 0;
  for (uint8_t k = 0; k < len; k++) u = (u << 8) | p[k];
  float raw;
  if (r.isSigned) {
    uint32_t sign = 1u << (len * 8 - 1);
    int64_t s = (u & sign) ? (int64_t)u - ((int64_t)1 << (len * 8)) : (int64_t)u;
    raw = (float)s;
  } else {
    raw = (float)u;
  }
  return r.convert(raw);
}

// ---------------- subscriptions ----------------

void PollScheduler::addChannel(uint64_t& mask, uint16_t ch) const {
  int i = readIndex(ch);
  if (i >= 0) {
    mask |= (uint64_t)1 << i;
    return;
  }
  if (const DerivedChannel* d = derivedById(ch))
    for (int k = 0; k < d->count; k++) {
      int j = readIndex(d->sources[k]);
      if (j >= 0) mask |= (uint64_t)1 << j;
    }
}

bool PollScheduler::subscribe(uint32_t id, float rateHz, const uint16_t* channels, int n, uint32_t now, uint32_t ttlMs,
                              bool background) {
  if (n <= 0) {
    unsubscribe(id);
    return true;
  }
  expire(now);
  Sub* slot = nullptr;
  for (auto& s : subs_)
    if (s.used && s.id == id) slot = &s;
  if (!slot)
    for (auto& s : subs_)
      if (!s.used) {
        slot = &s;
        break;
      }
  if (!slot) return false;
  slot->used = true;
  slot->id = id;
  slot->rateHz = rateHz < 0 ? 0 : rateHz;
  slot->seenAt = now;
  slot->ttl = ttlMs ? ttlMs : cfg_.subscriptionTtlMs;
  slot->mask = 0;
  slot->background = background;
  for (int k = 0; k < n; k++) addChannel(slot->mask, channels[k]);
  return true;
}

void PollScheduler::unsubscribe(uint32_t id) {
  for (auto& s : subs_)
    if (s.used && s.id == id) s.used = false;
}

void PollScheduler::expire(uint32_t now) {
  for (auto& s : subs_)
    if (s.used && s.ttl != UINT32_MAX && elapsed(now, s.seenAt, s.ttl + 1)) s.used = false;
}

int PollScheduler::subscriberCount(uint32_t now) {
  expire(now);
  int c = 0;
  for (auto& s : subs_) c += s.used && !s.background;
  return c;
}

void PollScheduler::recompute(uint32_t now) {
  expire(now);
  bool any = false;
  for (auto& s : subs_) any |= s.used && !s.background;
  for (int i = 0; i < n_; i++) {
    float hz = any ? 0 : reads_[i].defaultHz * cfg_.idleScale;
    for (auto& s : subs_) {
      if (!s.used || !(s.mask & ((uint64_t)1 << i))) continue;
      float r = s.rateHz > 0 ? s.rateHz : reads_[i].defaultHz;
      if (r > hz) hz = r;
    }
    if (any && hz == 0 && reads_[i].channel == cfg_.alwaysChannel) hz = reads_[i].defaultHz;
    st_[i].hz = hz;
  }
}

float PollScheduler::wantedHz(uint16_t channel, uint32_t now) {
  recompute(now);
  int i = readIndex(channel);
  return (i >= 0 && st_[i].supported) ? st_[i].hz : 0;
}

// ---------------- request cycle ----------------

float PollScheduler::score(int i, uint32_t now) const {
  if (!st_[i].everReq) return 1e9f;
  return (float)(uint32_t)(now - st_[i].lastReq) * st_[i].hz / 1000.0f;
}

size_t PollScheduler::nextRequest(uint32_t now, uint8_t* buf, size_t cap) {
  if (awaiting_) return 0;
  uint32_t gap = cfg_.minGapMs;
  if (anySent_ && (!everReplied_ || elapsed(now, lastReplyAt_, cfg_.noEcuAfterMs))) gap = cfg_.noEcuGapMs;
  if (anySent_ && !elapsed(now, sentAt_, gap)) return 0;
  recompute(now);

  // candidates, most overdue first (insertion sort: n is small)
  int idx[MAX_READS];
  float sc[MAX_READS];
  int c = 0;
  for (int i = 0; i < n_; i++) {
    if (!st_[i].supported || st_[i].hz <= 0) continue;
    float s = score(i, now);
    if (s < cfg_.packThreshold) continue;
    int k = c++;
    while (k > 0 && sc[k - 1] < s) {
      sc[k] = sc[k - 1];
      idx[k] = idx[k - 1];
      k--;
    }
    sc[k] = s;
    idx[k] = i;
  }
  if (c == 0 || sc[0] < 1.0f) return 0;

  int take[MAX_DIDS];
  int t = 0;
  if (st_[idx[0]].suspect) {
    take[t++] = idx[0];                // suspect DIDs go alone, to find out which one the ECU rejects
  } else {
    for (int k = 0; k < c && t < maxDidsNow_; k++)
      if (!st_[idx[k]].suspect) take[t++] = idx[k];
  }
  if (cap < (size_t)(1 + 2 * t)) return 0;

  size_t len = 0;
  buf[len++] = 0x22;
  for (int k = 0; k < t; k++) {
    int i = take[k];
    buf[len++] = (uint8_t)(reads_[i].did >> 8);
    buf[len++] = (uint8_t)reads_[i].did;
    cur_[k] = (int8_t)i;
    curPrevReq_[k] = st_[i].lastReq;
    curPrevEver_[k] = st_[i].everReq;
    st_[i].lastReq = now;
    st_[i].everReq = true;
  }
  curN_ = t;
  awaiting_ = true;
  anySent_ = true;
  sentAt_ = now;
  deadline_ = now + cfg_.timeoutMs;
  stats_.requests++;
  return len;
}

void PollScheduler::requestNotSent() {
  if (!awaiting_) return;
  for (int k = 0; k < curN_; k++) {
    st_[cur_[k]].lastReq = curPrevReq_[k];
    st_[cur_[k]].everReq = curPrevEver_[k];
  }
  curN_ = 0;
  awaiting_ = false;
  if (stats_.requests) stats_.requests--;
}

// The ECU refused (or left out) the DIDs of the request in flight.
void PollScheduler::rejectCurrent() {
  if (curN_ > 1) {
    for (int k = 0; k < curN_; k++) st_[cur_[k]].suspect = true;
  } else if (curN_ == 1) {
    ReadState& s = st_[cur_[0]];
    s.suspect = true;
    if (++s.nrcCount >= cfg_.dropAfterNrc && s.supported) {
      s.supported = false;
      stats_.dropped++;
    }
  }
}

void PollScheduler::tick(uint32_t now) {
  if (awaiting_ && (int32_t)(now - deadline_) >= 0) {
    awaiting_ = false;
    curN_ = 0;
    stats_.timeouts++;
  }
}

int PollScheduler::handleResponse(const uint8_t* d, size_t n, uint32_t now, PollValue* out, int cap) {
  if (n == 0) return 0;

  if (d[0] == 0x7F) {                  // negative response
    if (n < 3 || d[1] != 0x22) return 0;
    uint8_t nrc = d[2];
    if (nrc == 0x78) {                 // response pending: wait longer
      if (awaiting_) deadline_ = now + cfg_.pendingTimeoutMs;
      return 0;
    }
    if (!awaiting_) return 0;
    stats_.nrcs++;
    stats_.lastNrc = nrc;
    if (nrc == 0x31) {                 // request out of range: some DID isn't supported
      rejectCurrent();
    } else if ((nrc == 0x13 || nrc == 0x14) && curN_ > 1) {
      maxDidsNow_ = curN_ / 2 < 1 ? 1 : curN_ / 2;
    }
    awaiting_ = false;
    curN_ = 0;
    lastReplyAt_ = now;                // the ECU is alive
    everReplied_ = true;
    return 0;
  }

  if (d[0] != 0x62) return 0;
  bool answered[MAX_DIDS] = {false};
  bool forCurrent = false;
  int count = 0;
  size_t i = 1;
  while (i + 2 <= n) {
    uint16_t did = (uint16_t)((d[i] << 8) | d[i + 1]);
    int r = readIndexByDid(did);
    if (r < 0) break;                  // unknown DID: can't know its length
    const EcuRead& rd = reads_[r];
    if (i + 2 + rd.len > n) break;
    float v = decode(rd, d + i + 2);
    i += 2 + rd.len;
    if (count < cap) out[count++] = PollValue{rd.channel, v};
    st_[r].suspect = false;
    st_[r].nrcCount = 0;
    if (awaiting_)
      for (int k = 0; k < curN_; k++)
        if (cur_[k] == r) {
          answered[k] = true;
          forCurrent = true;
        }
  }
  if (count == 0 && !forCurrent) {
    if (!awaiting_ || i != n) return 0;   // not ours / unparseable
    rejectCurrent();                      // positive reply without any of our DIDs
    awaiting_ = false;
    curN_ = 0;
    lastReplyAt_ = now;
    everReplied_ = true;
    return 0;
  }
  if (forCurrent) {
    for (int k = 0; k < curN_; k++)
      if (!answered[k]) st_[cur_[k]].suspect = true;   // ECU left it out
    awaiting_ = false;
    curN_ = 0;
  }
  lastReplyAt_ = now;
  everReplied_ = true;
  stats_.replies++;
  return count;
}

}  // namespace halo
