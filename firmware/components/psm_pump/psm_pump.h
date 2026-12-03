#pragma once

#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/components/output/float_output.h"
#include "pump_curve.h"

namespace esphome {
namespace psm_pump {

// The dimmer sits between the machine's own pump switch and the pump, so its Z-C output only
// sees mains while the machine calls the pump. What it shows depends on the machine (the pulse
// widths are settings; see firmware/machines/). Example, Breville Bambino at 60 Hz:
//   idle (pump not called): ~55 pulses/s, ~9-11 ms wide: leakage through the machine's switch
//   machine pre-infusion:   ~120 pulses/s (8.3 ms apart), 0.5-4 ms wide
//   machine full power:     ~60 pulses/s (16.7 ms apart), ~480 us wide
// So a pulse only counts as real mains if its WIDTH is in the valid window, and "machine at
// full power" means narrow valid pulses one mains cycle apart.
struct PSMStore {
  ISRInternalGPIOPin gate;
  ISRInternalGPIOPin zc;
  bool active_high{true};  // RISING edge configured = the pulse is a HIGH level

  volatile bool passthrough{true};  // true: gate held ON, the machine's own control passes through untouched
  volatile uint8_t level{0};        // 0..100 % of mains cycles passed (when not in passthrough)
  volatile int16_t acc{0};          // Bresenham accumulator: spreads passed cycles evenly

  // Edge tracking (every accepted leading edge, valid or not: used as the PSM cycle clock)
  volatile uint32_t last_edge_us{0};
  volatile uint32_t last_cycle_us{0};
  volatile uint32_t last_probe_ms{0};
  volatile bool in_pulse{false};
  volatile uint32_t pulse_start_us{0};

  // Valid (real mains) pulses
  volatile uint32_t last_valid_us{0};
  volatile uint32_t last_valid_ms{0};
  volatile uint32_t full_since_ms{0};  // start of the current run of full-power pulses
  volatile uint32_t last_full_ms{0};   // last narrow pulse one mains cycle after the previous one
  volatile uint32_t valid_count{0};    // read-and-reset: "Line pulses per second" (passthrough)
  volatile uint32_t full_count{0};     // read-and-reset: "Line pulses per second" (PSM)
  volatile uint32_t nonfull_total{0};  // valid pulses that are NOT full-power (pre-infusion pattern), running total
  volatile uint8_t run{0};             // valid pulses in a row, each <= RUN_GAP after the previous one
  volatile uint32_t last_run_ms{0};    // last valid pulse that was part of a run of >= RUN_MIN

  // Diagnostics (read-and-reset by log_zc_diag)
  volatile uint32_t d_edges{0}, d_noise{0}, d_valid{0}, d_full{0};
  volatile uint32_t d_w_sum{0}, d_w_n{0}, d_w_min{UINT32_MAX}, d_w_max{0};

  // Settings
  uint32_t min_interval_us{6000};
  uint32_t valid_w_min_us{250};
  uint32_t valid_w_max_us{6000};
  uint32_t full_w_max_us{1200};
  uint32_t probe_interval_ms{500};
  // Derived from the mains frequency (defaults: 60 Hz)
  uint32_t full_gap_min_us{14000};  // full-power pulses are one mains cycle apart: this ...
  uint32_t full_gap_max_us{24000};  // ... to this
  uint32_t cycle_min_us{12000};     // a new PSM cycle starts at the first edge this long after the last
  // Shot start: this many valid pulses in a row, each at most run_gap after the previous one
  uint32_t run_gap_us{40000};
  uint8_t run_min{4};

  static void gpio_intr(PSMStore *store);
};

class PSMOutput : public output::FloatOutput, public Component {
 public:
  void set_gate_pin(InternalGPIOPin *pin) { this->gate_pin_ = pin; }
  void set_zero_cross_pin(InternalGPIOPin *pin) { this->zc_pin_ = pin; }
  void set_min_zero_cross_interval(uint32_t us) { this->store_.min_interval_us = us; }
  void set_valid_pulse_width(uint32_t min_us, uint32_t max_us) {
    this->store_.valid_w_min_us = min_us;
    this->store_.valid_w_max_us = max_us;
  }
  void set_full_power_pulse_width_max(uint32_t us) { this->store_.full_w_max_us = us; }
  void set_probe_interval(uint32_t ms) { this->store_.probe_interval_ms = ms; }
  void set_mains_frequency(float hz) {
    const float period_us = 1e6f / hz;
    this->store_.full_gap_min_us = (uint32_t) (period_us * 0.84f);
    this->store_.full_gap_max_us = (uint32_t) (period_us * 1.44f);
    this->store_.cycle_min_us = (uint32_t) (period_us * 0.72f);
    this->steady_gap_ms_ = (uint32_t) (period_us * 2.4f / 1000.0f);
  }
  void set_shot_start(uint8_t pulses, uint32_t max_gap_us) {
    this->store_.run_min = pulses;
    this->store_.run_gap_us = max_gap_us;
  }
  void set_zero_cross_timeout(uint32_t ms) { this->zc_timeout_ms_ = ms; }
  void set_zero_cross_interrupt_type(gpio::InterruptType t) { this->zc_edge_ = t; }
  void set_diagnostics(bool on) { this->diagnostics_ = on; }

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::HARDWARE; }

  /// Passthrough ON: gate held on, so whatever the machine's board sends reaches the pump unchanged.
  /// Passthrough OFF: pulse-skip modulation at the commanded level.
  void set_passthrough(bool on);
  bool is_passthrough() const { return this->store_.passthrough; }

  /// True while the machine is calling the pump.
  ///  Passthrough: any valid pulse counts (idle leakage gives none).
  ///  PSM: only full-power pulses count. Our own gating makes the idle leakage produce
  ///  valid-width pulses, but never narrow pulses spaced one cycle apart.
  bool mains_present() const;
  /// How long the machine has been at steady full power (narrow pulses one cycle apart), in ms.
  /// 0 if the pump isn't being called.
  uint32_t continuous_ms() const;
  /// Milliseconds since the last valid (real mains) pulse; UINT32_MAX if none yet.
  uint32_t ms_since_valid() const {
    const uint32_t last = this->store_.last_valid_ms;
    return last == 0 ? UINT32_MAX : millis() - last;
  }
  /// Running total of valid non-full-power pulses (e.g. the machine's pre-infusion pattern).
  uint32_t nonfull_pulses() const { return this->store_.nonfull_total; }
  /// Currently commanded power, 0..100 % (100 while in passthrough).
  float get_level_pct() const { return this->store_.passthrough ? 100.0f : this->store_.level; }

  /// Pulses that show the machine calling the pump, since the last call ("Line pulses per second"):
  /// valid pulses in passthrough, full-power pulses in PSM.
  uint32_t take_pulse_count();

 protected:
  void write_state(float state) override;
  void log_zc_diag_();

  InternalGPIOPin *gate_pin_{nullptr};
  InternalGPIOPin *zc_pin_{nullptr};
  uint32_t zc_timeout_ms_{600};
  uint32_t steady_gap_ms_{40};  // continuous_ms(): full power counts as steady only while pulses keep coming
  gpio::InterruptType zc_edge_{gpio::INTERRUPT_RISING_EDGE};
  bool diagnostics_{false};
  uint32_t last_diag_ms_{0};
  PSMStore store_;
};

}  // namespace psm_pump
}  // namespace esphome
