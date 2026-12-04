#pragma once
// Plain C++ (no ESPHome deps) so it can be unit-tested on a PC.
// Runs one profile during a shot: which step is active and what power it asks for.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "profile_parser.h"

namespace esphome {
namespace shot_profiles {

class ProfileRunner {
 public:
  static constexpr float FLOW_SETTLE_S = 1.0f;  // ignore scale flow this long into a step (it lags)
  static constexpr float FLOW_HOLD_S = 0.5f;    // a flow trigger must hold this long
  static constexpr float SKIP_S = 0.1f;         // a weight trigger met this soon = step skipped

  /// Start a shot with a copy of the profile (edits during the shot don't affect it).
  void start(const std::vector<Step> &steps) {
    this->steps_ = steps;
    this->idx_ = 0;
    this->t0_ = 0;
    this->base_w_ = NAN;
    this->since_ = NAN;
    this->no_scale_ = false;
    this->notes_.clear();
    this->event_.clear();
  }

  /// t: seconds since the ESP32 took over. weight: net cup grams, flow: g/s (NAN = no scale).
  /// Returns pump power, % of full 0..100 (100 for an empty profile).
  float update(float t, float weight, float flow) {
    if (this->steps_.empty())
      return 100.0f;
    for (int guard = 0; guard < 64 && this->idx_ + 1 < this->steps_.size(); guard++) {
      if (!this->check_exit_(t, weight, flow))
        break;
    }
    const Step &s = this->steps_[this->idx_];
    const float el = t - this->t0_;
    if (s.seconds <= 0 || el >= s.seconds)
      return s.end;
    return s.start + (s.end - s.start) * (el < 0 ? 0 : el / s.seconds);
  }

  const char *step_name() const {
    return this->steps_.empty() ? "Empty profile (full power)" : this->steps_[this->idx_].name.c_str();
  }
  size_t step_index() const { return this->idx_; }
  /// Steps that ended early or waited for a trigger, e.g. "Soak 3.2g 6.1s, Peak max 12s".
  std::string notes() const {
    return this->no_scale_ ? (this->notes_.empty() ? "no scale" : this->notes_ + ", no scale") : this->notes_;
  }
  /// The last step change, for the log ("" if none since the last call).
  std::string take_event() {
    std::string e;
    e.swap(this->event_);
    return e;
  }

 protected:
  bool check_exit_(float t, float w, float f) {
    const Step &s = this->steps_[this->idx_];
    const float el = t - this->t0_;
    if (s.until == UNTIL_NONE) {
      if (el < s.seconds)
        return false;
      this->advance_(this->t0_ + s.seconds, "", s.name + ": done");
      return true;
    }
    const bool is_flow = s.until == UNTIL_FLOW_ABOVE || s.until == UNTIL_FLOW_BELOW;
    const bool scale = !std::isnan(w) && (!is_flow || !std::isnan(f));
    if (!scale) {
      // No scale (or it dropped out): a timed step.
      this->since_ = NAN;
      if (el < s.seconds)
        return false;
      this->no_scale_ = true;
      this->advance_(t, "", s.name + ": done (no scale, timed)");
      return true;
    }
    char how[40];
    bool met = false;
    switch (s.until) {
      case UNTIL_WEIGHT:
        met = w >= s.value;
        if (met && el < SKIP_S)
          snprintf(how, sizeof(how), "skipped %.1fg", w);
        else
          snprintf(how, sizeof(how), "%.1fg %.1fs", w, el);
        break;
      case UNTIL_WEIGHT_REL:
        if (std::isnan(this->base_w_))
          this->base_w_ = w;
        met = w - this->base_w_ >= s.value;
        snprintf(how, sizeof(how), "+%.1fg %.1fs", w - this->base_w_, el);
        break;
      default: {
        const bool c = s.until == UNTIL_FLOW_ABOVE ? f >= s.value : f <= s.value;
        if (el < FLOW_SETTLE_S || !c) {
          this->since_ = NAN;
        } else {
          if (std::isnan(this->since_))
            this->since_ = t;
          met = t - this->since_ >= FLOW_HOLD_S;
        }
        snprintf(how, sizeof(how), "%.1fg/s %.1fs", f, el);
      }
    }
    if (met) {
      this->advance_(t, s.name + " " + how, s.name + ": trigger " + ProfileParser::until_str(s) + " (" + how + ")");
      return true;
    }
    if (el >= s.cap()) {
      snprintf(how, sizeof(how), "max %gs", s.cap());
      this->advance_(t, s.name + " " + how, s.name + ": " + how + " reached, trigger " +
                                                  ProfileParser::until_str(s) + " not met");
      return true;
    }
    return false;
  }

  void advance_(float t_next, const std::string &note, const std::string &event) {
    if (!note.empty()) {
      if (!this->notes_.empty())
        this->notes_ += ", ";
      this->notes_ += note;
    }
    this->event_ = event + " -> " + this->steps_[this->idx_ + 1].name;
    this->idx_++;
    this->t0_ = t_next;
    this->base_w_ = NAN;
    this->since_ = NAN;
  }

  std::vector<Step> steps_;
  size_t idx_{0};
  float t0_{0};       // when the current step started
  float base_w_{NAN};  // weight when the current step started (for +Ng)
  float since_{NAN};   // when the flow condition became true
  bool no_scale_{false};
  std::string notes_;
  std::string event_;
};

}  // namespace shot_profiles
}  // namespace esphome
