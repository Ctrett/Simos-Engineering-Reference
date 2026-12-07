#include "alerts.h"

#include "channels_gen.h"

namespace halo {

bool AlertEngine::add(const AlertRule& r) {
  if (n_ >= MAX_RULES || (isnan(r.warn) && isnan(r.crit))) return false;
  for (int i = 0; i < n_; i++)
    if (rules_[i].rule.channel == r.channel) return false;
  float h = 0.1f;
  if (const ChannelInfo* c = channelById(r.channel))
    if (!isnan(c->min) && !isnan(c->max) && fabsf(c->max - c->min) * 0.01f > h) h = fabsf(c->max - c->min) * 0.01f;
  rules_[n_++] = Slot{r, h, 0, false};
  return true;
}

int AlertEngine::update(uint16_t channel, float v, uint8_t* levelOut) {
  if (isnan(v)) return -1;
  for (int i = 0; i < n_; i++) {
    Slot& s = rules_[i];
    if (s.rule.channel != channel) continue;
    const float w = s.rule.warn, c = s.rule.crit;
    const bool low = !isnan(w) && !isnan(c) && c < w;
    // reached(limit, extra): value is past the limit, with extra hysteresis toward "safe"
    auto reached = [&](float limit, float extra) {
      if (isnan(limit)) return false;
      return low ? v <= limit + extra : v >= limit - extra;
    };
    uint8_t lv = 0;
    if (reached(c, s.level >= 2 ? s.hyst : 0)) lv = 2;
    else if (reached(w, s.level >= 1 ? s.hyst : 0)) lv = 1;
    if (lv == s.level) return -1;
    if (lv > s.level) s.acked = false;
    s.level = lv;
    if (lv == 0) s.acked = false;
    if (levelOut) *levelOut = lv;
    return i;
  }
  return -1;
}

void AlertEngine::ack(uint16_t channel) {
  for (int i = 0; i < n_; i++)
    if (rules_[i].rule.channel == channel) rules_[i].acked = true;
}

bool AlertEngine::reset(int i) {
  if (i < 0 || i >= n_ || rules_[i].level == 0) return false;
  rules_[i].level = 0;
  rules_[i].acked = false;
  return true;
}

void ShiftLight::set(const float* rpm, int n) {
  if (n > MAX_STAGES) n = MAX_STAGES;
  if (n < 0) n = 0;
  n_ = n;
  for (int i = 0; i < n; i++) rpm_[i] = rpm[i];
  // keep them ascending
  for (int i = 1; i < n_; i++)
    for (int k = i; k > 0 && rpm_[k] < rpm_[k - 1]; k--) {
      float t = rpm_[k];
      rpm_[k] = rpm_[k - 1];
      rpm_[k - 1] = t;
    }
  stage_ = 0;
  level_ = 0;
}

bool ShiftLight::update(float rpm) {
  if (isnan(rpm) || n_ == 0) {         // no rpm (stale) or disabled: off
    stage_ = 0;
    bool changed = level_ != 0;
    level_ = 0;
    return changed;
  }
  int st = 0;
  for (int i = 0; i < n_; i++) {
    float limit = rpm_[i] - (i < stage_ ? HYSTERESIS_RPM : 0);
    if (rpm >= limit) st = i + 1;
  }
  stage_ = st;
  uint8_t lv;
  if (st == 0) lv = 0;
  else if (st >= n_) lv = 4;
  else lv = (uint8_t)(st > 3 ? 3 : st);
  if (lv == level_) return false;
  level_ = lv;
  return true;
}

}  // namespace halo
