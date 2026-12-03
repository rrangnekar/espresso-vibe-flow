#include "psm_pump.h"
#include "esphome/core/log.h"
#include <cmath>
#include <esp_heap_caps.h>

namespace esphome {
namespace psm_pump {

static const char *const TAG = "psm_pump";

// Timing windows (full-power gap, PSM cycle) come from the mains frequency: set_mains_frequency().
// Real mains comes as a train of pulses (120/s or 60/s). A flash write (settings, boot counter)
// briefly holds back this interrupt, which can make one or two idle leakage pulses measure
// narrow enough to pass as valid. So in passthrough a pump call only counts after run_min valid
// pulses in a row, each at most run_gap after the previous one (set_shot_start()).

// Fires on BOTH edges of the Z-C output; the pin level tells which one it is.
//
// Leading edge: the PSM cycle clock. Any accepted edge counts here, valid or not, because when
// our TRIAC skips a cycle the machine's switch can't latch (no current flows) and that cycle
// shows up as a wide leakage pulse. Pass/skip is decided once per full mains cycle and the gate
// is held for the whole cycle (a vibe pump makes one stroke per cycle).
//
// Trailing edge: the pulse width decides whether it was real mains (valid) or leakage/noise.
void IRAM_ATTR HOT PSMStore::gpio_intr(PSMStore *s) {
  const uint32_t now = micros();

  if (s->zc.digital_read() != s->active_high) {
    // ---- Trailing edge: classify the pulse by width ----
    if (!s->in_pulse)
      return;
    s->in_pulse = false;
    const uint32_t w = now - s->pulse_start_us;
    s->d_w_sum += w;
    s->d_w_n++;
    if (w < s->d_w_min) s->d_w_min = w;
    if (w > s->d_w_max) s->d_w_max = w;
    if (w < s->valid_w_min_us || w > s->valid_w_max_us)
      return;  // leakage (too wide) or a glitch (too narrow)

    const uint32_t now_ms = millis();
    const uint32_t gap = s->pulse_start_us - s->last_valid_us;
    s->last_valid_us = s->pulse_start_us;
    s->last_valid_ms = now_ms;
    if (gap <= s->run_gap_us) {
      if (s->run < 255) s->run++;
    } else {
      s->run = 1;
    }
    if (s->run >= s->run_min)
      s->last_run_ms = now_ms;
    s->valid_count++;
    s->d_valid++;
    const bool full = w <= s->full_w_max_us && gap >= s->full_gap_min_us && gap <= s->full_gap_max_us;
    if (full) {
      s->d_full++;
      s->full_count++;
      s->last_full_ms = now_ms;
    } else {
      s->full_since_ms = now_ms;  // pre-infusion pattern, a skipped cycle, or the first pulse
      s->nonfull_total++;
    }
    return;
  }

  // ---- Leading edge ----
  if (now - s->last_edge_us < s->min_interval_us) {
    s->d_noise++;
    return;
  }
  s->last_edge_us = now;
  s->in_pulse = true;
  s->pulse_start_us = now;
  s->d_edges++;

  if (s->passthrough) {
    s->gate.digital_write(true);
    return;
  }
  if (now - s->last_cycle_us < s->cycle_min_us)
    return;  // second edge of the same cycle
  s->last_cycle_us = now;

  bool pass = false;
  s->acc += s->level;
  if (s->acc >= 100) {
    s->acc -= 100;
    pass = true;
  }
  // Probe: pass at least one cycle every probe_interval, even at 0 %. Without current the
  // machine's switch looks idle, so this is the only way to see that it still calls the pump.
  const uint32_t now_ms = millis();
  if (!pass && now_ms - s->last_probe_ms >= s->probe_interval_ms)
    pass = true;
  if (pass)
    s->last_probe_ms = now_ms;
  s->gate.digital_write(pass);
}

void PSMOutput::setup() {
  this->gate_pin_->setup();
  this->store_.gate = this->gate_pin_->to_isr();
  this->gate_pin_->digital_write(this->store_.passthrough);
  this->zc_pin_->setup();
  this->store_.zc = this->zc_pin_->to_isr();
  this->store_.active_high = this->zc_edge_ == gpio::INTERRUPT_RISING_EDGE;
  this->zc_pin_->attach_interrupt(&PSMStore::gpio_intr, &this->store_, gpio::INTERRUPT_ANY_EDGE);
}

void PSMOutput::loop() {
  // Between shots, re-arm the accumulator so the next shot starts on a clean cycle boundary.
  if (!this->store_.passthrough && !this->mains_present())
    this->store_.acc = 0;
  if (this->diagnostics_)
    this->log_zc_diag_();
}

void PSMOutput::set_passthrough(bool on) {
  if (on == this->store_.passthrough)
    return;
  if (!on)
    this->store_.acc = 0;
  this->store_.passthrough = on;
  if (on)
    this->gate_pin_->digital_write(true);
}

bool PSMOutput::mains_present() const {
  const uint32_t last = this->store_.passthrough ? this->store_.last_run_ms : this->store_.last_full_ms;
  return last != 0 && (millis() - last) <= this->zc_timeout_ms_;
}

uint32_t PSMOutput::continuous_ms() const {
  // Only while full-power pulses are still arriving (one per 16.7/20 ms). Measured to the last
  // valid pulse, so a quiet gap after a short burst (steam) never counts as "steady".
  const uint32_t last = this->store_.last_valid_ms;
  if (last == 0 || millis() - last > this->steady_gap_ms_)
    return 0;
  return last - this->store_.full_since_ms;
}

uint32_t PSMOutput::take_pulse_count() {
  const uint32_t v = this->store_.passthrough ? this->store_.valid_count : this->store_.full_count;
  this->store_.valid_count = 0;
  this->store_.full_count = 0;
  return v;
}

void PSMOutput::log_zc_diag_() {
  const uint32_t now = millis();
  if (now - this->last_diag_ms_ < 1000)
    return;
  this->last_diag_ms_ = now;
  PSMStore &s = this->store_;
  const uint32_t n = s.d_w_n, sum = s.d_w_sum, wmin = s.d_w_min, wmax = s.d_w_max;
  const uint32_t edges = s.d_edges, noise = s.d_noise, valid = s.d_valid, full = s.d_full;
  s.d_w_n = 0; s.d_w_sum = 0; s.d_w_min = UINT32_MAX; s.d_w_max = 0;
  s.d_edges = 0; s.d_noise = 0; s.d_valid = 0; s.d_full = 0;
  ESP_LOGI("zcdiag", "edges=%u valid=%u full=%u noise=%u | width us avg=%u min=%u max=%u | %s lvl=%u | heap %u free, %u block",
           (unsigned) edges, (unsigned) valid, (unsigned) full, (unsigned) noise,
           (unsigned) (n ? sum / n : 0), (unsigned) (n ? wmin : 0), (unsigned) wmax,
           s.passthrough ? "PASS" : "PSM", (unsigned) s.level, (unsigned) heap_caps_get_free_size(MALLOC_CAP_8BIT),
           (unsigned) heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

void PSMOutput::write_state(float state) {
  long pct = lroundf(state * 100.0f);
  if (pct < 0)
    pct = 0;
  if (pct > 100)
    pct = 100;
  this->store_.level = static_cast<uint8_t>(pct);
}

void PSMOutput::dump_config() {
  ESP_LOGCONFIG(TAG, "PSM pump output:");
  LOG_PIN("  Gate Pin: ", this->gate_pin_);
  LOG_PIN("  Zero-Cross Pin: ", this->zc_pin_);
  ESP_LOGCONFIG(TAG, "  Min zero-cross interval: %u us", (unsigned) this->store_.min_interval_us);
  ESP_LOGCONFIG(TAG, "  Valid pulse width: %u-%u us", (unsigned) this->store_.valid_w_min_us,
                (unsigned) this->store_.valid_w_max_us);
  ESP_LOGCONFIG(TAG, "  Full-power pulse width max: %u us", (unsigned) this->store_.full_w_max_us);
  ESP_LOGCONFIG(TAG, "  Probe interval: %u ms", (unsigned) this->store_.probe_interval_ms);
  ESP_LOGCONFIG(TAG, "  Full-power gap: %u-%u us, cycle min %u us", (unsigned) this->store_.full_gap_min_us,
                (unsigned) this->store_.full_gap_max_us, (unsigned) this->store_.cycle_min_us);
  ESP_LOGCONFIG(TAG, "  Pump call starts after %u pulses <= %u us apart", (unsigned) this->store_.run_min,
                (unsigned) this->store_.run_gap_us);
  ESP_LOGCONFIG(TAG, "  Zero-cross timeout: %u ms", (unsigned) this->zc_timeout_ms_);
  LOG_FLOAT_OUTPUT(this);
}

}  // namespace psm_pump
}  // namespace esphome
