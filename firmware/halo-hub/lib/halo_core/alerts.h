// Alert limits and shift light, evaluated in the hub from the `alerts` and `shift` settings
// (spec/protocol.md "Settings keys"). Plain C++, unit tested on the host.
//
// Alert rule {"ch":"oil_temp","warn":120,"crit":130}: level 1 at >= warn, 2 at >= crit.
// If crit < warn the rule is a LOW limit (e.g. {"ch":"batt","warn":12,"crit":11.5}): level 1 at <= warn,
// 2 at <= crit. Either limit may be left out (NaN). A level only drops once the value is back past the
// limit by the hysteresis (1 % of the channel's display range, at least 0.1).
#pragma once
#include <math.h>
#include <stdint.h>

namespace halo {

struct AlertRule {
  uint16_t channel;
  float warn;
  float crit;
};

class AlertEngine {
 public:
  static constexpr int MAX_RULES = 16;

  void clear() { n_ = 0; }
  bool add(const AlertRule& r);          // false if full or channel already has a rule
  int count() const { return n_; }
  const AlertRule& rule(int i) const { return rules_[i].rule; }
  uint8_t level(int i) const { return rules_[i].level; }
  bool acked(int i) const { return rules_[i].acked; }

  // New value for a channel. Returns the rule index whose level changed (and its new level in *level),
  // or -1. NaN values don't change anything.
  int update(uint16_t channel, float value, uint8_t* level);
  // Someone tapped the alert: stop repeating it until its level rises again.
  void ack(uint16_t channel);
  // The channel went stale (no data): drop rule i to level 0. Returns true if it was active.
  bool reset(int i);

 private:
  struct Slot {
    AlertRule rule;
    float hyst;
    uint8_t level;
    bool acked;
  };
  Slot rules_[MAX_RULES];
  int n_ = 0;
};

class ShiftLight {
 public:
  static constexpr int MAX_STAGES = 8;
  static constexpr float HYSTERESIS_RPM = 50;

  void set(const float* rpm, int n);     // ascending thresholds; n = 0 disables
  int stages() const { return n_; }
  float threshold(int i) const { return rpm_[i]; }
  uint8_t level() const { return level_; }
  // Returns true if the level changed. Level = number of thresholds reached, clamped to 4
  // (protocol: 0 off ... 4 flash); the last threshold always means 4 (flash).
  bool update(float rpm);

 private:
  float rpm_[MAX_STAGES] = {0};
  int n_ = 0;
  uint8_t level_ = 0;
  int stage_ = 0;
};

}  // namespace halo
