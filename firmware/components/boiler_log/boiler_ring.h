#pragma once
// Ring buffer of boiler temperature, target and heater power, one of each a second. Plain C++, tested by
// tests/boiler_ring_test.cpp. It is sent to the web page as it is in memory (little-endian), so the layout
// here and readBoiler() in web/page.js belong together.
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace esphome::boiler_log {

struct BoilerRing {
  static constexpr uint16_t SIZE = 600;  // 10 minutes
  static constexpr uint16_t NONE16 = 0xFFFF;
  static constexpr uint8_t NONE8 = 0xFF;

  uint16_t size = SIZE;
  uint16_t head = 0;   // next to write
  uint16_t count = 0;
  uint16_t pad = 0;
  uint16_t temperature[SIZE];  // 0.1 C as displayed
  uint16_t target[SIZE];       // 0.1 C, NONE16 = heater off
  uint8_t heater[SIZE];        // %

  // NAN = not known.
  void add(float temp, float goal, float power) {
    this->temperature[this->head] = tenths(temp);
    this->target[this->head] = tenths(goal);
    this->heater[this->head] = std::isnan(power) ? NONE8 : (uint8_t) lroundf(power);
    this->head = (this->head + 1) % SIZE;
    if (this->count < SIZE)
      this->count++;
  }
  // What it was `seconds` ago (0 = the newest). False if that is further back than it goes.
  bool ago(uint16_t seconds, float &temp, float &power) const {
    if (seconds >= this->count)
      return false;
    const uint16_t i = (this->head + SIZE - 1 - seconds) % SIZE;
    temp = this->temperature[i] == NONE16 ? NAN : this->temperature[i] / 10.0f;
    power = this->heater[i] == NONE8 ? NAN : this->heater[i];
    return true;
  }

 private:
  static uint16_t tenths(float v) { return std::isnan(v) ? NONE16 : v <= 0 ? 0 : (uint16_t) lroundf(v * 10); }
};
static_assert(sizeof(BoilerRing) == 8 + 5 * BoilerRing::SIZE, "web/page.js reads this layout");

}  // namespace esphome::boiler_log
