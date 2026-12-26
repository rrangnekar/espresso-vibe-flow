// PID controller and step-test autotune, from textbook formulas. Plain C++, no libraries.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace esphome::boiler_heater {

// Output runs 0..1000 = 0..100 % power. Kp: output per C. Ki: output per C per second. Kd: output per C/s.
struct Gains {
  float kp = 0, ki = 0, kd = 0;
  bool operator==(const Gains &o) const { return kp == o.kp && ki == o.ki && kd == o.kd; }
  bool ok() const { return std::isfinite(kp) && std::isfinite(ki) && std::isfinite(kd) && kp > 0 && ki >= 0 && kd >= 0; }
};

class Pid {
 public:
  static constexpr float OUT_MAX = 1000;
  static constexpr uint32_t PERIOD_MS = 1000;
  static constexpr unsigned SLOPE_STEPS = 6;

  void gains(const Gains &g) { g_ = g; restart(); }
  void restart() { running_ = false; }  // the next update starts fresh

  // extra: power known to be needed anyway, added to the output. Call as often as you like: it acts once a second.
  float update(float target, float measured, float extra, uint32_t now) {
    if (!running_) {
      running_ = true;
      integral_ = 0;
      for (float &x : past_) x = measured;  // so the first step sees no sudden change
      steps_ = 0;
      at_ = now - PERIOD_MS;
    }
    if (now - at_ < PERIOD_MS) return out_;
    const float dt = (now - at_) / 1000.0f;
    at_ = now;
    const float error = target - measured;
    // Slope of the measurement, not of the error: changing the target gives no kick. Taken over several
    // seconds: a jumpy reading would otherwise add heat on each dip, with no way to take it back on each rise.
    float &oldest = past_[steps_++ % SLOPE_STEPS];
    const float slope = (measured - oldest) / (SLOPE_STEPS * dt);
    oldest = measured;
    const float fixed = g_.kp * error - g_.kd * slope + extra;
    const float next = integral_ + g_.ki * error * dt;
    const float wanted = fixed + next;
    // Anti-windup: at a limit, stop integrating further into it.
    if (!(wanted > OUT_MAX && error > 0) && !(wanted < 0 && error < 0)) integral_ = next;
    return out_ = std::min(std::max(fixed + integral_, 0.0f), OUT_MAX);
  }

 private:
  Gains g_{0, 0, 0};
  bool running_ = false;
  float integral_ = 0, past_[SLOPE_STEPS] = {}, out_ = 0;
  unsigned steps_ = 0;
  uint32_t at_ = 0;
};

// Autotune by step test: full power from cool, then read the curve the classic way (Ziegler and Nichols' reaction curve):
// steepest rise, and the delay where that tangent meets the starting temperature. Gains follow Skogestad's published rules
// for a process that keeps rising while heated.
class StepTuner {
 public:
  void start() { *this = StepTuner(); heating_ = true; }
  bool heating() const { return heating_; }
  bool done() const { return done_; }
  bool ok() const { return ok_; }
  const Gains &gains() const { return g_; }

  // One reading per second; t = seconds since start.
  void update(float temp, float t) {
    if (!heating_) return;
    if (n_ == 0) { t0_ = t; base_ = temp; }
    const float oldTemp = temp_[n_ % SPAN], oldTime = time_[n_ % SPAN];
    temp_[n_ % SPAN] = temp;
    time_[n_ % SPAN] = t;
    if (n_++ >= SPAN && t > oldTime) {
      const float rate = (temp - oldTemp) / (t - oldTime);
      if (rate > rate_ * 1.03f) {
        rate_ = rate;
        delay_ = (t + oldTime) / 2 - t0_ - ((temp + oldTemp) / 2 - base_) / rate;
        steady_ = 0;
      } else steady_++;
      if ((temp > base_ + 15 && steady_ >= 6) || temp > base_ + 40) { finish(); return; }
    }
    if (t - t0_ > 120) { heating_ = false; done_ = true; }  // no clear answer
  }

 private:
  static constexpr unsigned SPAN = 10;  // readings
  void finish() {
    heating_ = false;
    done_ = true;
    if (!(rate_ > 0.05f) || !std::isfinite(delay_)) return;
    const float d = std::max(delay_, 3.0f);
    g_.kp = Pid::OUT_MAX / (rate_ * 2 * d);  // aims to respond about as fast as the delay allows
    g_.ki = g_.kp / (8 * d);
    g_.kd = g_.kp * d / 2;                   // about half the delay is lag, which this term offsets
    ok_ = g_.ok();
  }
  Gains g_;
  bool heating_ = false, done_ = false, ok_ = false;
  float temp_[SPAN] = {}, time_[SPAN] = {}, base_ = 0, t0_ = 0, rate_ = 0, delay_ = 0;
  unsigned n_ = 0, steady_ = 0;
};

}  // namespace esphome::boiler_heater
