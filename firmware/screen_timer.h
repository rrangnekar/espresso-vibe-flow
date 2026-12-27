#pragma once
// Turns the OLED off after a while with nothing going on. Plain C++, tested by tests/heater_test.cpp.
#include <cstdint>

namespace evf {

class ScreenTimer {
 public:
  // Call often. busy = keep it on. wake = any number that changes when the controls are touched.
  // 0 minutes = never turn off.
  bool on(bool busy, uint32_t wake, float minutes, uint32_t now) {
    if (busy || !started_ || wake != wake_ || minutes != minutes_) {
      started_ = true;
      wake_ = wake;
      minutes_ = minutes;
      since_ = now;
      dark_ = false;
    }
    // Remembered, so the clock starting again after 49 days does not light the screen
    if (minutes_ > 0 && now - since_ >= minutes_ * 60000) dark_ = true;
    return !dark_;
  }

 private:
  bool started_ = false, dark_ = false;
  float minutes_ = 0;
  uint32_t wake_ = 0, since_ = 0;
};

}  // namespace evf
