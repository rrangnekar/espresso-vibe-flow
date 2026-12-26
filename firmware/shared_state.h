#pragma once
// What the features tell each other, so none of them has to know which others are in the build.
// Each one fills in its part; oled.yaml shows it, and core.yaml won't restart while busy().
#include <cmath>
#include <cstdint>
#include <string>

namespace evf {

struct SharedState {
  // flow.yaml
  bool shot = false;          // the pump is being called
  float shot_seconds = NAN;
  std::string phase, profile;
  // scale.yaml, shot-weight.yaml
  float scale = NAN;          // what the scale reads now
  float scale_timer = NAN;    // s, while the scale's own timer runs
  float last_timer = NAN;     // where it stopped, for a while after
  float last_cup = NAN;       // the cup weight to keep showing for a while after it is lifted or tared
  float grams = NAN;          // net weight in the cup during a shot
  // temperature.yaml
  bool has_temperature = false;
  float temperature = NAN;    // as displayed, offset included
  // heater.yaml
  bool has_heater = false;
  bool heater_on = false;     // a mode other than Off is selected
  std::string heater_label;   // "Brew 93°", "OFF"
  std::string heater_state;   // "Heating", "Ready", "Cooling"
  const char *alert = nullptr, *alert_action = "";  // a fault or note to show instead of the temperature
  bool fault = false;
  uint32_t wake = 0;          // goes up when somebody touches the controls

  bool busy() const { return this->shot || this->heater_on || this->fault; }
};

inline SharedState state;

// Sensor filter: passes changes, and an unchanged value only once a minute. Repeats (0 or NA while
// idle) crowd the web page's event stream.
class SkipRepeats {
 public:
  esphome::optional<float> operator()(float x) {
    const bool same = (std::isnan(x) && std::isnan(this->last_)) || x == this->last_;
    if (same && esphome::millis() - this->at_ < 60000)
      return {};
    this->last_ = x;
    this->at_ = esphome::millis();
    return x;
  }

 private:
  float last_{NAN};
  uint32_t at_{0};
};

}  // namespace evf
