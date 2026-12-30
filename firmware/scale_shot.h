#pragma once
// Finds shots from the scale alone, for machines without a pump dimmer (features/scale-shots.yaml).
// Time counts from the first drips. Plain C++, tested by tests/scale_shot_test.cpp.
#include <cmath>
#include <cstdint>

namespace evf {

class ScaleShot {
 public:
  struct Limits {
    float pause_s = 15;             // less than 1 g in this long: over
    float min_grams = 8, min_seconds = 8;
    float max_flow = 3;             // g/s on average: more is water without coffee
  };
  ScaleShot() = default;
  explicit ScaleShot(const Limits &limits) : limits_(limits) {}

  enum Event : uint8_t { NONE, STARTED, ENDED, DROPPED };  // DROPPED: a rinse, or something else on the scale

  // Call about 4 times a second. weight, timer: the scale's reading and its own timer (NAN = no scale, not
  // running). armed: a shot may start now.
  Event update(float weight, float timer, bool armed, uint32_t now) {
    const bool timer_started = !std::isnan(timer) && std::isnan(this->timer_) && timer < 3;
    this->timer_ = timer;
    return this->active_ ? this->during_(weight, now) : this->idle_(weight, timer_started, armed, now);
  }
  bool active() const { return this->active_; }
  float grams() const { return this->good_ + this->offset_ - this->base_; }
  // From the first drips: until now, or once the shot has ended, until the coffee stopped flowing.
  float seconds(uint32_t now) const { return ((this->active_ ? now : this->flow_at_) - this->start_) / 1000.0f; }

 private:
  static constexpr float BUMP = 2.5f;                    // g between two calls: not coffee
  static constexpr float FIRST_DRIPS = 0.5f;             // g within DRIP_TIME
  static constexpr uint32_t DRIP_TIME = 5000, SETTLE = 3000;
  static constexpr uint32_t FIRST_GRAM_MAX = 30000;      // longer after the scale's timer was started by hand
  static constexpr uint32_t FLOWING = 3000;              // 1 g within this long is flow, slower is dripping
  static constexpr uint32_t LOST_MAX = 2000;             // the cup is lifted, or the scale is gone
  static constexpr uint32_t SHOT_MAX = 180000;
  static constexpr float TARE_FROM = 3, TARE_TO = 1;     // g
  static constexpr uint32_t TARE_TIME = 500;             // a lifted cup only passes zero

  Event idle_(float w, bool timer_started, bool armed, uint32_t now) {
    if (std::isnan(w)) {
      this->good_ = NAN;
      return NONE;
    }
    if (std::isnan(this->good_) || std::fabs(w - this->good_) >= BUMP) {
      this->bump_at_ = this->mark_at_ = now;
      this->mark_ = w;
    }
    this->good_ = w;
    if (w < this->mark_ || now - this->mark_at_ > DRIP_TIME) {
      this->mark_ = w;
      this->mark_at_ = now;
    }
    const bool drips = w >= this->mark_ + FIRST_DRIPS && now - this->bump_at_ > SETTLE;
    if (!armed || !(drips || timer_started))
      return NONE;
    this->active_ = true;
    this->base_ = drips ? this->mark_ : w;
    this->offset_ = 0;
    this->mark_ = 0;
    this->start_ = this->mark_at_ = this->flow_at_ = this->good_at_ = this->zero_at_ = now;
    return STARTED;
  }

  Event during_(float w, uint32_t now) {
    // A tare on the scale: count on from the weight before it.
    if (std::isnan(w) || this->good_ < TARE_FROM || std::fabs(w) > TARE_TO) {
      this->zero_at_ = now;
    } else if (now - this->zero_at_ >= TARE_TIME) {
      this->offset_ += this->good_ - w;
      this->good_ = w;
    }
    const float away = (now - this->good_at_) / 1000.0f;  // s since the last good reading
    if (!std::isnan(w) && w >= this->good_ - 1 && w <= this->good_ + BUMP + 5 * away) {
      this->good_ = w;
      this->good_at_ = now;
    }
    const float g = this->grams();
    if (g >= this->mark_ + 1) {
      if (now - this->mark_at_ <= FLOWING || this->mark_ == 0) this->flow_at_ = now;
      this->mark_ = g;
      this->mark_at_ = now;
    }
    const uint32_t pause_max = this->mark_ > 0 ? (uint32_t) (this->limits_.pause_s * 1000) : FIRST_GRAM_MAX;
    const bool lost = now - this->good_at_ > LOST_MAX, stopped = now - this->mark_at_ > pause_max;
    if (!lost && !stopped && now - this->start_ <= SHOT_MAX)
      return NONE;
    this->active_ = false;
    const float s = this->seconds(now);
    const bool coffee = g >= this->limits_.min_grams && s >= this->limits_.min_seconds && g <= this->limits_.max_flow * s;
    return coffee ? ENDED : DROPPED;
  }

  Limits limits_;
  bool active_{false};
  float timer_{NAN}, good_{NAN}, base_{0}, offset_{0}, mark_{0};
  uint32_t bump_at_{0}, mark_at_{0}, start_{0}, flow_at_{0}, good_at_{0}, zero_at_{0};
};

}  // namespace evf
