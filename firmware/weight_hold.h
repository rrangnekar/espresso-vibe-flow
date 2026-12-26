#pragma once
// Keeps the last cup weight for the display when the cup is lifted or the scale tared after a shot.
// Plain C++, tested by tests/weight_hold_test.cpp.
#include <cmath>
#include <cstdint>

namespace evf {

class WeightHold {
 public:
  // Call with every reading, a few times a second. Returns the weight to keep showing, NAN = none.
  // Only a weight that built up gradually from zero counts: an empty cup put on and tared does not.
  float update(float w, uint32_t now, uint32_t hold_ms) {
    if (std::isnan(w)) {
      this->filling_ = this->holding_ = false;
      return NAN;
    }
    if (this->filling_ && w >= this->cup_ - MAX_DROP && w <= this->cup_ + MAX_RISE) {
      this->cup_ = w;
      this->steady_at_ = now;
    } else if (this->filling_ && w < EMPTY && this->cup_ >= MIN_CUP) {
      this->held_ = this->cup_;
      this->held_at_ = now;
      this->holding_ = true;
      this->filling_ = false;
    } else if (this->filling_ && now - this->steady_at_ > SETTLE_MS) {
      this->filling_ = false;  // something else was put on or taken off
    }
    if (!this->filling_ && std::fabs(w) < EMPTY) {
      this->filling_ = true;
      this->cup_ = w;
      this->steady_at_ = now;
    }
    if (this->holding_ && (w >= EMPTY || now - this->held_at_ >= hold_ms)) this->holding_ = false;
    return this->holding_ ? this->held_ : NAN;
  }

 private:
  static constexpr float EMPTY = 1, MIN_CUP = 5;         // g
  static constexpr float MAX_RISE = 5, MAX_DROP = 3;     // g from one reading to the next
  static constexpr uint32_t SETTLE_MS = 2000;            // a press or a bump may last this long

  bool filling_{false}, holding_{false};
  float cup_{0}, held_{0};
  uint32_t steady_at_{0}, held_at_{0};
};

}  // namespace evf
