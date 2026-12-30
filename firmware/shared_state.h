#pragma once
// What the features tell each other, so none of them has to know which others are in the build.
// Each one fills in its part; oled.yaml shows it, and core.yaml won't restart while busy().
#include <cmath>
#include <cstdint>
#include <string>

namespace evf {

struct ShotSummary {
  float seconds = NAN, grams = NAN;
  float pi_seconds = NAN, pi_grams = NAN;         // the machine's own pre-infusion
  float average_power = NAN, minimum_power = NAN;
  std::string profile, triggers;                  // triggers: what ended each step
};

struct SharedState {
  // flow.yaml
  bool shot = false;          // the pump is being called: the display switches to the shot
  float shot_seconds = NAN;
  std::string phase, profile;
  // scale.yaml, shot-weight.yaml
  float scale = NAN;          // what the scale reads now
  float scale_timer = NAN;    // s, while the scale's own timer runs
  float last_timer = NAN;     // where it stopped, for a while after
  float last_cup = NAN;       // the cup weight to keep showing for a while after it is lifted or tared
  float grams = NAN;          // net weight in the cup during a shot
  // flow.yaml or scale-shots.yaml, for history.yaml. NAN = nothing measures it now.
  bool recording = false;     // a shot is running
  float power = NAN;          // pump power, raw %
  float flow = NAN;           // g/s
  float pump_seconds = NAN;   // how long the pump's power has been known, NAN = it isn't
  float pump_duty = 1;        // 0..1, 1 = full power
  float bar = NAN;            // estimated pressure (shared/pressure.yaml)
  ShotSummary last_shot;      // filled in just before shot_ended runs
  // temperature.yaml
  bool has_temperature = false;
  float temperature = NAN;    // as displayed, offset included
  float offset = NAN;         // sensor minus water
  // The boiler `seconds` ago, from the last 10 minutes. False if it isn't known. nullptr = no probe.
  bool (*boiler_ago)(uint16_t seconds, float &temperature, float &heater_power) = nullptr;
  // heater.yaml
  float target = NAN;         // C as displayed, NAN = off
  float heater_power = NAN;   // %
  float shot_heating = NAN;   // %
  bool has_heater = false;
  bool brewing = false;       // Brew is selected
  bool heater_on = false;     // a mode other than Off is selected
  std::string heater_label;   // "Brew 93°", "OFF"
  std::string heater_state;   // "Heating", "Ready", "Cooling"
  const char *alert = nullptr, *alert_action = "";  // a fault or note to show instead of the temperature
  bool fault = false;
  uint32_t wake = 0;          // goes up when somebody touches the controls

  bool busy() const { return this->shot || this->recording || this->heater_on || this->fault; }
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
