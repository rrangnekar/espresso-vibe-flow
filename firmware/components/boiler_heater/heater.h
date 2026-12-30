// Heater control: modes, limits and safety. Plain C++, so tests/heater_test.cpp runs this same code.
// Rule: always Off at start. Heats only after select(). Every fault and time limit ends at Off, never back to heating.
// Temperatures here are at the boiler sensor, in C: what the page shows plus the offset.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "pid.h"

namespace esphome::boiler_heater {

enum class Mode : uint8_t { Off, Brew, Steam, Autotune };
enum class Fault : uint8_t { None, Sensor, OverTemp, NotHeating, StuckOn };

constexpr uint32_t SECOND = 1000, MINUTE = 60 * SECOND;

// What depends on the machine. Set from the machine file; the defaults only keep a bare Heater safe.
struct BoilerConfig {
  // Limits at the sensor, in C. The heater replaces the machine's thermostats, so without this code
  // only the thermal fuse is left.
  float brew_max = 115, steam_max = 140;  // highest targets
  float trip = 155;                       // off, with a fault
  // How the boiler responds. Measured by a full-power heat-up: see docs/temperature-control.md.
  float heat_rate = 1.0f;                 // C/s at full power
  float heat_lag = 30;                    // s until the sensor sees most of the heat
  float heat_loss = 0.0007f;              // share of the difference to room temperature lost per second
  float steam_ready_below = 20;           // steam is usable this far below its target
  float watts = 1100;                     // for shot heating
};

constexpr float TUNE_START_LIMIT = 50, TUNE_TRIP = 125;

// ---- Time limits ----
constexpr uint32_t BREW_TIME = 30 * MINUTE;
constexpr uint32_t STEAM_TIME = 10 * MINUTE, STEAM_TIME_TOTAL = 20 * MINUTE;  // from Ready, and from the button
constexpr uint32_t BOOT_IGNORE = 2 * SECOND;     // selections this soon after start are ignored
constexpr uint32_t SENSOR_TIMEOUT = 3 * SECOND;
constexpr uint32_t SSR_CYCLE = 2 * SECOND;       // part power = on for part of each cycle

// ---- Fault checks ----
constexpr uint32_t NO_RISE_TIME = 90 * SECOND;   // full power this long...
constexpr float NO_RISE = 3, NO_RISE_BELOW = 90;  // ...must warm a boiler below 90 C by this much
constexpr uint32_t STUCK_GRACE = 45 * SECOND;    // off this long, then...
constexpr float STUCK_RISE = 8;                  // ...a rise like this means the SSR failed on

constexpr float ROOM = 22;
// Share of the heat still on its way to count on while water or steam cools the boiler.
constexpr float FALLING_SHARE = 0.3f;

// ---- Shot heating: replaces the heat that a shot's cold water takes ----
constexpr float WATER_IN = 23;         // C
constexpr float WATER_HEAT = 4.18f;    // J per g per C
constexpr float PUCK_WATER = 15;       // g the puck holds back before the first drips
constexpr float FIRST_DRIPS = 0.5f;    // g in the cup
constexpr float SHOT_HEAT_MAX = 0.5f;  // most power it asks for
constexpr float SHOT_HEAT_TIME = 8;    // s to replace what is owed

// ---- Control ----
constexpr float STEAM_AIM = 5, STEAM_BAND = 3;  // on/off heating: switch off this far above target; gap before on again
constexpr float BREW_BAND = 2;                  // brew switches off at the target: nothing cools a boiler that went over
constexpr float BREW_NEAR = 2;                  // this close, PID takes over from on/off, and Ready can come on
constexpr float BREW_READY_LOST = 5;
constexpr uint32_t BREW_READY_TIME = 3 * SECOND;
constexpr float STEAM_READY_LOST = 8;           // further below than steam_ready_below

class Heater {
 public:
  // ---- Settings ----
  void configure(const BoilerConfig &c) { cfg_ = c; }
  void targets(float brew, float steam) { brewTarget_ = brew; steamTarget_ = steam; }
  // Brew heats on/off whenever it is more than this far below target.
  void fastBelow(float c) { if (std::isfinite(c)) fastBelow_ = std::max(c, BREW_NEAR + 1); }
  // share: how much of the shot's heat to replace, 0 = off. brew: water temperature, without the offset.
  void shotHeating(float share, float brew) {
    shotShare_ = std::isfinite(share) ? std::min(std::max(share, 0.0f), 1.5f) : 0;
    shotRise_ = std::isfinite(brew) ? std::max(0.0f, brew - WATER_IN) : 0;
  }
  void gains(const Gains &g) {
    if (g == gains_) return;
    gains_ = g;
    pid_.gains(g);
  }

  // ---- Inputs ----
  // Returns false if refused. Off is always accepted. Choosing the current mode again only restarts its time limit.
  bool select(Mode m, uint32_t now) {
    note_ = nullptr;
    if (m == Mode::Off) { stop(); return true; }
    if (now < BOOT_IGNORE || fault_ == Fault::StuckOn || !valid_ || raw_ > cfg_.trip - 5) return false;
    if (m == Mode::Autotune && raw_ > TUNE_START_LIMIT) { stop(); note_ = "Cool below 50C first"; return false; }
    if (m == mode_ && m != Mode::Autotune) { since_ = readyAt_ = now; return true; }
    stop();
    fault_ = Fault::None;
    mode_ = m;
    since_ = now;
    if (m == Mode::Autotune) tuner_.start();
    return true;
  }

  // Every sensor reading, about once a second. NAN = failed reading.
  void sample(float t, uint32_t now) {
    if (std::isnan(t)) {
      valid_ = false;
      duty_ = cycleDuty_ = 0;
      if (mode_ == Mode::Autotune) trip(Fault::Sensor);  // a gap would spoil the measurement
      return;
    }
    if (!seen_) offSince_ = now;
    filter(t);
    seen_ = valid_ = true;
    lastGood_ = now;
    if (raw_ >= cfg_.trip) trip(Fault::OverTemp);
    if (mode_ == Mode::Autotune) tune(now);
    updateReady(now);
    checkRising(now);
    checkStuck(now);
  }

  // Coffee in the cup so far in this shot, a few times a second. NAN = no shot running, or no scale.
  // Every gram means as much cold water has gone into the boiler. Counts from Ready on.
  void coffee(float grams) {
    if (std::isnan(grams) || mode_ != Mode::Brew) { cup_ = NAN; owed_ = 0; return; }
    float water = 0;
    if (!std::isnan(cup_)) water = std::max(0.0f, grams - cup_);
    else if (ready_ && grams >= FIRST_DRIPS) { water = PUCK_WATER; cup_ = grams; }
    cup_ = std::max(cup_, grams);  // stays NAN until the first drips
    owed_ += water * WATER_HEAT * shotRise_ * shotShare_ * cfg_.heat_rate / cfg_.watts;
  }

  // Call often (every 50 ms). Returns whether the SSR should be on right now.
  bool tick(uint32_t now) {
    if (seen_ && now - lastGood_ >= SENSOR_TIMEOUT) {
      valid_ = false;
      if (mode_ != Mode::Off) trip(Fault::Sensor);
    }
    if (timeUp(now)) stop();
    trackHeat(now);
    control(now);
    if (now - cycleStart_ >= SSR_CYCLE) { cycleStart_ = now; cycleDuty_ = duty_; }
    on_ = mode_ != Mode::Off && valid_ && now - cycleStart_ < static_cast<uint32_t>(cycleDuty_ * SSR_CYCLE);
    return on_;
  }

  // True once after a successful autotune, with the new gains.
  bool tuned(Gains &g) {
    if (!tuned_) return false;
    tuned_ = false;
    g = tuner_.gains();
    return true;
  }

  // ---- State ----
  Mode mode() const { return mode_; }
  Fault fault() const { return fault_; }
  bool valid() const { return valid_; }
  bool ready() const { return ready_; }
  bool cooling() const {
    if (mode_ != Mode::Brew && mode_ != Mode::Steam) return false;
    return raw_ > target() + (mode_ == Mode::Steam ? 2 * STEAM_AIM : 1.5f);
  }
  float duty() const { return duty_; }  // 0..1
  float target() const {
    return mode_ == Mode::Steam ? std::min(steamTarget_, cfg_.steam_max) : std::min(brewTarget_, cfg_.brew_max);
  }
  const char *note() const { return note_; }  // result or refusal to show until the next selection
  const char *modeName() const {
    switch (mode_) {
      case Mode::Brew: return "Brew";
      case Mode::Steam: return "Steam";
      case Mode::Autotune: return "Autotune";
      default: return "Off";
    }
  }
  const char *status() const {
    switch (fault_) {
      case Fault::Sensor: return "Off: sensor lost while heating";
      case Fault::OverTemp: return "Off: boiler too hot";
      case Fault::NotHeating: return "Off: not heating, check power";
      case Fault::StuckOn: return "HEATER STUCK ON: UNPLUG NOW";
      default: break;
    }
    if (!valid_) return "No sensor reading";
    if (mode_ == Mode::Off) return note_ ? note_ : "Off";
    if (mode_ == Mode::Autotune) return "Autotuning";
    if (ready_) return "Ready";
    return cooling() ? "Too hot, cooling" : "Heating";
  }

 private:
  void stop() {
    mode_ = Mode::Off;
    duty_ = cycleDuty_ = owed_ = 0;
    pid_.restart();
    ready_ = wasReady_ = nearTarget_ = rising_ = warmingUp_ = fullPower_ = false;
  }
  void trip(Fault f) {
    if (fault_ != Fault::StuckOn) fault_ = f;
    stop();
  }
  bool timeUp(uint32_t now) const {
    if (mode_ == Mode::Off) return false;
    if (mode_ != Mode::Steam) return now - since_ >= BREW_TIME;
    return now - since_ >= STEAM_TIME_TOTAL || (wasReady_ && now - readyAt_ >= STEAM_TIME);
  }

  // ---- Temperature: now, and where it is heading ----
  void filter(float t) {
    if (!valid_) last3_[0] = last3_[1] = last3_[2] = t;
    last3_[count_++ % 3] = t;
    const float a = last3_[0], b = last3_[1], c = last3_[2];
    raw_ = std::max(std::min(a, b), std::min(std::max(a, b), c));  // middle one: ignores a single bad reading
    for (int i = 5; i > 0; i--) history_[i] = seen_ ? history_[i - 1] : raw_;
    history_[0] = raw_;
    trend_ = (history_[0] - history_[5]) / 5;  // C/s
  }
  // Heat already put in that the sensor has not seen yet, as the rise still to come.
  void trackHeat(uint32_t now) {
    const float dt = std::min((now - lastTick_) / 1000.0f, 1.0f);
    lastTick_ = now;
    // During a shot, all heat above what holds the temperature counts, whoever asked for it.
    if (!std::isnan(cup_) && shotShare_ > 0) owed_ = std::max(0.0f, owed_ - cfg_.heat_rate * ((on_ ? 1 : 0) - holding()) * dt);
    coming_ += (cfg_.heat_rate * (on_ ? 1 : 0) - coming_ / cfg_.heat_lag) * dt;
  }
  // Power that just replaces the heat lost at the target.
  float holding() const { return cfg_.heat_loss * std::max(0.0f, target() - ROOM) / cfg_.heat_rate; }
  float heading() const { return raw_ + coming_ * (trend_ < -0.05f ? FALLING_SHARE : 1); }

  // A partly empty boiler heats faster than a full one, so also go by how fast it is rising now.
  float brewHeading() const { return std::max(heading(), raw_ + std::max(0.0f, trend_) * cfg_.heat_lag); }

  // ---- Control: sets duty_ ----
  void control(uint32_t now) {
    if (mode_ == Mode::Autotune) { duty_ = valid_ && tuner_.heating() ? 1 : 0; return; }
    const bool usable = valid_ && gains_.ok() && !std::isnan(brewTarget_) && !std::isnan(steamTarget_);
    if (mode_ == Mode::Off || !usable) {
      duty_ = cycleDuty_ = 0;
      pid_.restart();
    } else if (mode_ == Mode::Steam) {
      onOff(heading(), target() + STEAM_AIM, STEAM_BAND);
    } else {
      brew(now);
    }
  }
  void brew(uint32_t now) {
    const float error = target() - raw_;
    if (error > fastBelow_) warmingUp_ = true;
    // PID takes over once it is close, or once all the heat has arrived and it is a little short.
    else if (warmingUp_ && !fullPower_ && coming_ < BREW_NEAR && brewHeading() > target() - fastBelow_) warmingUp_ = false;
    if (error < BREW_NEAR) warmingUp_ = fullPower_ = false;
    if (warmingUp_) { onOff(brewHeading(), target(), BREW_BAND); return; }
    const float fade = std::min(1.0f, std::max(0.0f, 1 + error / 2));  // fades out above the target
    const float out = pid_.update(target(), raw_, holding() * fade * Pid::OUT_MAX, now);
    duty_ = std::isfinite(out) ? out / Pid::OUT_MAX : 0;
    // The larger of the two, not the sum: PID sees the same drop, only later.
    if (owed_ > 0) {
      const float replace = holding() + owed_ / (cfg_.heat_rate * SHOT_HEAT_TIME);
      duty_ = std::max(duty_, std::min(SHOT_HEAT_MAX, replace * fade));
    }
  }
  // Like a thermostat, but judging by where the temperature is heading, because the reading runs late.
  void onOff(float heading, float offAt, float band) {
    if (heading >= offAt) fullPower_ = false;
    else if (heading < offAt - band) fullPower_ = true;
    duty_ = fullPower_ ? 1 : 0;
    if (!fullPower_) cycleDuty_ = 0;  // off at once, not at the end of the cycle
    pid_.restart();
  }
  void tune(uint32_t now) {
    if (raw_ > TUNE_TRIP) { trip(Fault::OverTemp); return; }
    tuner_.update(raw_, (now - since_) / 1000.0f);
    if (!tuner_.done()) return;
    stop();  // Off, whatever the result
    tuned_ = tuner_.ok();
    note_ = tuned_ ? "Autotune done" : "Autotune failed";
  }

  // ---- Checks, once per reading ----
  void updateReady(uint32_t now) {
    const float below = target() - raw_;
    bool ready = ready_;
    if (mode_ == Mode::Steam) {
      if (below <= cfg_.steam_ready_below) ready = true;
      else if (below > cfg_.steam_ready_below + STEAM_READY_LOST) ready = false;
    } else if (mode_ != Mode::Brew || std::fabs(below) > (ready_ ? BREW_READY_LOST : BREW_NEAR)) {
      ready = nearTarget_ = false;
    } else if (!nearTarget_) {
      nearTarget_ = true;
      nearSince_ = now;
    } else if (now - nearSince_ >= BREW_READY_TIME) {
      ready = true;
    }
    if (ready && !wasReady_) { wasReady_ = true; readyAt_ = now; }
    ready_ = ready;
  }
  void checkRising(uint32_t now) {
    if (duty_ < 0.95f || raw_ >= NO_RISE_BELOW) { rising_ = false; return; }
    if (!rising_ || raw_ >= riseFrom_ + NO_RISE) { rising_ = true; riseSince_ = now; riseFrom_ = raw_; }
    else if (now - riseSince_ >= NO_RISE_TIME) trip(Fault::NotHeating);
  }
  void checkStuck(uint32_t now) {
    if (duty_ > 0) offSince_ = now;
    const uint32_t off = now - offSince_;
    // Lowest and highest that the last 6 readings agree on, so a jumpy sensor does not look like heating.
    const float low = *std::max_element(history_, history_ + 6), high = *std::min_element(history_, history_ + 6);
    if (off < STUCK_GRACE) offLowest_ = low + coming_;  // allow for heat still on its way
    else if (low < offLowest_) offLowest_ = low;
    else if (high >= offLowest_ + STUCK_RISE) trip(Fault::StuckOn);
    if (off > 0x7fffffffu) offSince_ = now - STUCK_GRACE;  // the clock wraps after 49 days
  }

  // Settings
  BoilerConfig cfg_;
  float brewTarget_ = NAN, steamTarget_ = NAN, fastBelow_ = 7;
  Gains gains_{0, 0, 0};

  // Mode
  Mode mode_ = Mode::Off;
  Fault fault_ = Fault::None;
  const char *note_ = nullptr;
  uint32_t since_ = 0, readyAt_ = 0;
  bool ready_ = false, wasReady_ = false, tuned_ = false;

  // Sensor
  bool seen_ = false, valid_ = false;
  float raw_ = NAN, last3_[3] = {}, history_[6] = {}, trend_ = 0;
  unsigned count_ = 0;
  uint32_t lastGood_ = 0;

  // Control
  Pid pid_;
  StepTuner tuner_;
  float shotShare_ = 0, shotRise_ = 0;
  float cup_ = NAN;  // most coffee seen in this shot, g
  float owed_ = 0;   // C the boiler still has to be warmed by to make up for its water
  bool warmingUp_ = false, fullPower_ = false, on_ = false;
  float duty_ = 0, cycleDuty_ = 0, coming_ = 0;
  uint32_t cycleStart_ = 0, lastTick_ = 0;

  // Checks
  bool nearTarget_ = false, rising_ = false;
  float riseFrom_ = 0, offLowest_ = 0;
  uint32_t nearSince_ = 0, riseSince_ = 0, offSince_ = 0;
};

}  // namespace esphome::boiler_heater
