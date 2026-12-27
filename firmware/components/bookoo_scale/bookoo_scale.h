#pragma once

#include <cmath>
#include <string>
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/ble_client/ble_client.h"
#include "esphome/components/esp32_ble_tracker/esp32_ble_tracker.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/core/component.h"

namespace esphome {
namespace bookoo_scale {

namespace espbt = esphome::esp32_ble_tracker;

/// Bookoo scale over BLE: live weight / flow / battery, plus tare and timer start for a shot.
/// Found by advertised name prefix; reconnects on its own when the scale wakes up.
class BookooScale : public Component, public ble_client::BLEClientNode, public espbt::ESPBTDeviceListener {
 public:
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  bool parse_device(const ble_device_base::ESPBTDevice &device) override;
  void gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                           esp_ble_gattc_cb_param_t *param) override;

  void set_name_prefix(const std::string &p) { this->name_prefix_ = p; }
  void set_weight_sensor(sensor::Sensor *s) { this->weight_sensor_ = s; }
  void set_flow_sensor(sensor::Sensor *s) { this->flow_sensor_ = s; }
  void set_battery_sensor(sensor::Sensor *s) { this->battery_sensor_ = s; }
  void set_status_sensor(text_sensor::TextSensor *s) { this->status_sensor_ = s; }
  void set_low_battery(int pct) { this->low_battery_ = pct; }

  /// Tare and start the scale's timer for a new shot, in any scale mode (see start_shot() in the .cpp).
  /// Sent over ~0.5 s from loop(); the reading is checked ~1.5 s after the call. False if not connected.
  bool start_shot();
  /// Tare only. False if not connected.
  bool tare();
  /// Off: disconnect and leave the scale for another device.
  void set_in_use(bool on) { this->in_use_ = on; }
  bool is_connected() const { return this->connected_; }
  /// Latest weight in grams (NAN if not connected or no data for 2 s).
  float weight() const;
  /// Seconds on the scale's own timer while it is running, otherwise NAN.
  float timer() const;
  /// Where the timer stopped, for hold_ms after that, otherwise NAN. Ignores runs under 5 s.
  float last_timer(uint32_t hold_ms) const;
  float flow() const { return this->connected_ ? this->flow_ : NAN; }

 protected:
  bool send_command_(uint8_t cmd, uint8_t d1 = 0, uint8_t d2 = 0);
  void parse_weight_(const uint8_t *d, uint16_t len);
  void set_connected_(bool c);
  void publish_status_();
  void run_shot_start_();

  std::string name_prefix_;
  bool in_use_{true};
  bool address_found_{false};
  bool connected_{false};
  uint16_t weight_handle_{0};
  uint16_t command_handle_{0};

  float weight_{NAN};
  float flow_{NAN};
  int battery_{-1};
  uint32_t last_data_ms_{0};
  int32_t timer_ms_{-1};           // as sent by the scale; -1 = nothing received yet
  uint32_t timer_moved_ms_{0};     // when it last went up
  bool timer_running_{false};
  int32_t timer_final_ms_{0};      // where it last stopped
  uint32_t last_publish_ms_{0};
  uint32_t shot_start_ms_{0};  // when start_shot() was called
  uint8_t shot_start_step_{0}; // 0 = idle; 1..3 = next command to send; 4 = check the reading
  float published_weight_{NAN};
  float published_flow_{NAN};

  sensor::Sensor *weight_sensor_{nullptr};
  sensor::Sensor *flow_sensor_{nullptr};
  sensor::Sensor *battery_sensor_{nullptr};
  text_sensor::TextSensor *status_sensor_{nullptr};
  int low_battery_{15};
  std::string status_;
};

}  // namespace bookoo_scale
}  // namespace esphome
