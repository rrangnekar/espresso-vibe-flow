#pragma once
// Plain C++ (no ESPHome deps) so it can be tested on a PC.
//
// Rough pump pressure from flow, using the pump's datasheet curve at full power.
// With pulse-skip modulation each passed cycle is a full stroke, so at a raw duty d the pump
// delivers about d x its full-power flow at the current pressure. So:
//   full-power-equivalent flow = measured flow / d   ->   read the pressure off the curve.
// It's an estimate: the scale sees the cup, not the pump, so it only holds in steady flow.

#include <cmath>
#include <cstdlib>

namespace evf {

/// curve: "bar:ml_per_min,bar:ml_per_min,..." in rising pressure, e.g. "0:675,4:480,...,16:0".
/// ml_min: full-power-equivalent flow. Returns bar, or NAN if the curve is empty or invalid.
inline float pressure_from_flow(const char *curve, float ml_min) {
  float pb = 0, pq = 0;  // previous point
  bool have = false;
  const char *s = curve;
  while (s && *s) {
    char *end;
    const float bar = strtof(s, &end);
    if (end == s || *end != ':')
      return __builtin_nanf("");
    s = end + 1;
    const float q = strtof(s, &end);
    if (end == s)
      return __builtin_nanf("");
    s = (*end == ',') ? end + 1 : end;
    if (!have) {
      if (ml_min >= q)
        return bar;  // more flow than at the lowest pressure: as low as the curve goes
      have = true;
    } else if (ml_min >= q) {
      // between (pb, pq) and (bar, q); flow falls as pressure rises
      return pb + (bar - pb) * (pq - ml_min) / (pq - q);
    }
    pb = bar;
    pq = q;
  }
  return have ? pb : __builtin_nanf("");  // less flow than at the top of the curve
}

/// The live estimate: averages scale flow and raw pump power, then reads the pressure off the
/// curve. Used by the firmware and by the offline shot simulator. min_flow (g/s): no estimate below it,
/// for machines where the ESP32 can't tell a slow shot from a stopped pump.
class PressureEstimator {
 public:
  PressureEstimator(const char *curve, float smoothing_s, float min_power_pct, float min_weight_g, float min_flow = 0)
      : curve_(curve), tau_(smoothing_s), min_power_(min_power_pct / 100.0f), min_weight_(min_weight_g),
        min_flow_(min_flow) {}

  /// The ESP32 took over: the machine was at full power.
  void start() {
    this->flow_ = NAN;
    this->duty_ = 1.0f;
  }
  /// dt_s: time since the last call. duty: raw power 0..1. flow: scale g/s and weight: cup grams
  /// (NAN = no scale). t_s: time since the handover. Returns bar, or NAN when there's no estimate.
  float update(float dt_s, float duty, float flow, float weight, float t_s) {
    const float a = dt_s >= this->tau_ ? 1.0f : dt_s / this->tau_;
    this->duty_ += a * (duty - this->duty_);
    if (std::isnan(flow))
      this->flow_ = NAN;
    else
      this->flow_ = std::isnan(this->flow_) ? flow : this->flow_ + a * (flow - this->flow_);
    const bool ok = this->curve_ != nullptr && this->curve_[0] != 0 && t_s >= this->tau_ &&
                    !std::isnan(this->flow_) && this->duty_ >= this->min_power_ && !std::isnan(weight) &&
                    weight >= this->min_weight_ && (this->min_flow_ <= 0 || this->flow_ >= this->min_flow_);
    if (!ok)
      return NAN;
    const float f = this->flow_ > 0 ? this->flow_ : 0.0f;
    return pressure_from_flow(this->curve_, f * 60.0f / this->duty_);  // g/s ~ ml/s
  }

 protected:
  const char *curve_;
  float tau_, min_power_, min_weight_, min_flow_;
  float flow_{NAN}, duty_{1.0f};
};

}  // namespace evf
