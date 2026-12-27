// Three-position Brew / Off / Steam switch. Plain C++ so the tests can run it.
// It acts only when moved, so the web page works too and the latest choice wins.
#pragma once
#include "heater.h"

namespace esphome::boiler_heater {

class ModeSwitch {
 public:
  // Give it both contacts often. True when the switch was moved: choose `to`.
  bool moved(bool brew, bool steam, uint32_t now, Mode &to) {
    // A broken wire looks like the middle, and both contacts at once is a wiring fault: both mean Off.
    const Mode at = brew == steam ? Mode::Off : brew ? Mode::Brew : Mode::Steam;
    if (!started_ || at != last_) { started_ = true; last_ = at; since_ = now; return false; }
    if (now - since_ < SETTLE || (known_ && at == position_)) return false;
    const bool first = !known_;
    known_ = true;
    position_ = to = at;
    if (at == Mode::Off) { armed_ = true; return !first; }
    return armed_;  // after a restart it must have been in the middle before it can heat
  }

 private:
  static constexpr uint32_t SETTLE = 100;  // ms: longer than contact bounce and than passing the middle quickly
  Mode last_ = Mode::Off, position_ = Mode::Off;
  uint32_t since_ = 0;
  bool started_ = false, known_ = false, armed_ = false;
};

}  // namespace esphome::boiler_heater
