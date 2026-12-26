#pragma once
// Runs Heater (heater.h) on the ESP32 and switches the SSR. Settings and readings come from features/heater.yaml.
#include "esphome/components/output/binary_output.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "heater.h"

namespace esphome::boiler_heater {

class BoilerHeater : public Component, public Heater {
 public:
  void set_output(output::BinaryOutput *ssr) { this->ssr_ = ssr; }
  bool choose(Mode m) { return this->select(m, millis()); }
  void off() {
    this->choose(Mode::Off);
    this->ssr_->turn_off();
  }

  void setup() override { this->ssr_->turn_off(); }
  void loop() override { this->ssr_->set_state(this->tick(millis())); }
  void on_shutdown() override { this->off(); }
  float get_setup_priority() const override { return setup_priority::HARDWARE; }

 private:
  output::BinaryOutput *ssr_{nullptr};
};

}  // namespace esphome::boiler_heater
