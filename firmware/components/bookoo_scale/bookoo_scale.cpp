#include "bookoo_scale.h"
#include "esphome/core/log.h"

namespace esphome {
namespace bookoo_scale {

static const char *const TAG = "bookoo_scale";
static const uint16_t SERVICE_UUID = 0x0FFE;
static const uint16_t WEIGHT_CHAR_UUID = 0xFF11;
static const uint16_t COMMAND_CHAR_UUID = 0xFF12;
static const uint8_t PRODUCT = 0x03;
static const uint8_t TYPE_COMMAND = 0x0A;
static const uint8_t TYPE_WEIGHT = 0x0B;
static const uint32_t PUBLISH_MS = 250;     // live values to the web page / HA at 4 Hz
static const uint32_t STALE_MS = 2000;       // no packet for this long = no weight
static const uint32_t TIMER_STOPPED_MS = 1200;  // no change for this long = timer stopped
static const uint8_t CMD_TARE = 0x01;
static const uint8_t CMD_STOP_TIMER = 0x05;
static const uint8_t CMD_TARE_AND_START = 0x07;
static const uint32_t CMD_SPACING_MS = 250;  // between the shot-start commands
static const uint32_t CHECK_AFTER_MS = 1500; // the reading should be ~0 by now
static const float TARE_ZERO_G = 1.0f;

bool BookooScale::parse_device(const ble_device_base::ESPBTDevice &device) {
  if (!this->in_use_ || this->address_found_)
    return false;
  const auto name = device.get_name();
  if (name.size() < this->name_prefix_.size() ||
      std::string(name.c_str(), this->name_prefix_.size()) != this->name_prefix_)
    return false;
  char mac[ble_device_base::ESPBTDevice::MAC_ADDRESS_PRETTY_BUFFER_SIZE];
  ESP_LOGI(TAG, "Found scale '%s' at %s", std::string(name.c_str(), name.size()).c_str(),
           device.address_str_to(mac));
  this->address_found_ = true;
  this->parent()->set_address(device.address_uint64());  // the BLE client connects on the next advert
  return true;
}

void BookooScale::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                                      esp_ble_gattc_cb_param_t *param) {
  switch (event) {
    case ESP_GATTC_OPEN_EVT:
      if (param->open.status == ESP_GATT_OK)
        ESP_LOGI(TAG, "Scale connected, discovering services");
      break;
    case ESP_GATTC_CLOSE_EVT:
    case ESP_GATTC_DISCONNECT_EVT:
      if (this->connected_)
        ESP_LOGW(TAG, "Scale disconnected%s", this->in_use_ ? " (asleep or out of range)" : "");
      this->weight_handle_ = 0;
      this->command_handle_ = 0;
      this->set_connected_(false);
      break;
    case ESP_GATTC_SEARCH_CMPL_EVT: {
      auto *w = this->parent()->get_characteristic(SERVICE_UUID, WEIGHT_CHAR_UUID);
      auto *c = this->parent()->get_characteristic(SERVICE_UUID, COMMAND_CHAR_UUID);
      if (w == nullptr || c == nullptr) {
        ESP_LOGW(TAG, "Bookoo service 0x0FFE / characteristics FF11, FF12 not found");
        break;
      }
      this->weight_handle_ = w->handle;
      this->command_handle_ = c->handle;
      auto err = this->parent()->register_for_notify(this->weight_handle_);
      if (err)
        ESP_LOGW(TAG, "register_for_notify failed: %d", err);
      break;
    }
    case ESP_GATTC_REG_FOR_NOTIFY_EVT:
      if (param->reg_for_notify.handle != this->weight_handle_)
        break;
      if (param->reg_for_notify.status != ESP_GATT_OK) {
        ESP_LOGW(TAG, "Weight notifications refused: %d", param->reg_for_notify.status);
        break;
      }
      // Handles are kept as plain numbers, so the client may free its GATT cache now.
      this->node_state = espbt::ClientState::ESTABLISHED;
      this->set_connected_(true);
      this->send_command_(0x08, 0x00);  // scale-side flow smoothing off: raw flow, less lag
      ESP_LOGI(TAG, "Receiving weight");
      break;
    case ESP_GATTC_NOTIFY_EVT:
      if (param->notify.handle == this->weight_handle_)
        this->parse_weight_(param->notify.value, param->notify.value_len);
      break;
    default:
      break;
  }
}

// 20-byte weight packet: 03 0B | ms(3) | unit | sign | g*100 (3) | sign | g/s*100 (2) | battery |
//                        standby(2) | buzzer | smoothing | reserved | XOR checksum
void BookooScale::parse_weight_(const uint8_t *d, uint16_t len) {
  if (len < 20 || d[0] != PRODUCT || d[1] != TYPE_WEIGHT)
    return;
  uint8_t chk = d[0];
  for (int i = 1; i < 19; i++)
    chk ^= d[i];
  if (chk != d[19]) {
    ESP_LOGV(TAG, "Checksum mismatch, packet dropped");
    return;
  }
  int32_t w = ((int32_t) d[7] << 16) | ((int32_t) d[8] << 8) | d[9];
  if (d[6] == '-')
    w = -w;
  int32_t f = ((int32_t) d[11] << 8) | d[12];
  if (d[10] == '-')
    f = -f;
  // The packet has no "running" flag, so the timer counts as running while its value goes up.
  const int32_t timer = ((int32_t) d[2] << 16) | ((int32_t) d[3] << 8) | d[4];
  if (this->timer_ms_ >= 0 && timer > this->timer_ms_) {
    this->timer_moved_ms_ = millis();
    if (!this->timer_running_)
      ESP_LOGI(TAG, "Scale timer started");
    this->timer_running_ = true;
  } else if (this->timer_running_ && (timer < this->timer_ms_ || millis() - this->timer_moved_ms_ > TIMER_STOPPED_MS)) {
    ESP_LOGI(TAG, "Scale timer stopped at %.1f s", this->timer_ms_ / 1000.0f);
    this->timer_running_ = false;
    this->timer_final_ms_ = this->timer_ms_;
  }
  this->timer_ms_ = timer;
  this->weight_ = w / 100.0f;
  this->flow_ = f / 100.0f;
  this->last_data_ms_ = millis();
  if (d[13] != this->battery_) {
    this->battery_ = d[13];
    if (this->battery_sensor_ != nullptr)
      this->battery_sensor_->publish_state(this->battery_);
  }
}

void BookooScale::loop() {
  // Applied here because the client enables itself during setup, after the saved switch is restored.
  if (this->parent()->enabled != this->in_use_)
    this->parent()->set_enabled(this->in_use_);
  const uint32_t now = millis();
  this->run_shot_start_();
  if (now - this->last_publish_ms_ < PUBLISH_MS)
    return;
  this->last_publish_ms_ = now;
  this->publish_status_();
  const float w = this->weight(), f = this->flow();
  // Publish only on change (0.1 g / 0.1 g/s), so an idle scale doesn't flood the page.
  auto changed = [](float a, float b) {
    return std::isnan(a) != std::isnan(b) || (!std::isnan(a) && std::fabs(a - b) >= 0.05f);
  };
  if (this->weight_sensor_ != nullptr && changed(w, this->published_weight_)) {
    this->published_weight_ = w;
    this->weight_sensor_->publish_state(w);
  }
  if (this->flow_sensor_ != nullptr && changed(f, this->published_flow_)) {
    this->published_flow_ = f;
    this->flow_sensor_->publish_state(f);
  }
}

float BookooScale::weight() const {
  if (!this->connected_ || this->last_data_ms_ == 0 || millis() - this->last_data_ms_ > STALE_MS)
    return NAN;
  return this->weight_;
}

float BookooScale::timer() const {
  return this->timer_running_ && !std::isnan(this->weight()) ? this->timer_ms_ / 1000.0f : NAN;
}

float BookooScale::last_timer(uint32_t hold_ms) const {
  if (this->timer_running_ || this->timer_final_ms_ < 5000 || millis() - this->timer_moved_ms_ > hold_ms)
    return NAN;
  return this->timer_final_ms_ / 1000.0f;
}

bool BookooScale::tare() { return this->send_command_(CMD_TARE); }

// A new shot: stop, then tare + start twice. Per Bookoo's protocol this zeroes the scale and starts
// its timer in every mode: timing mode (stop is ignored unless running; tare + start resets and
// restarts), weight mode (tare only), and auto mode, where tare + start is ignored while the last
// shot is still "running": stop ends it, the first tare + start returns from "done" to "ready",
// the second starts the timer (it is ignored if the first already did).
bool BookooScale::start_shot() {
  if (!this->connected_ || this->command_handle_ == 0)
    return false;
  this->shot_start_ms_ = millis();
  this->shot_start_step_ = 1;
  this->run_shot_start_();
  return true;
}

void BookooScale::run_shot_start_() {
  if (this->shot_start_step_ == 0)
    return;
  const uint32_t since = millis() - this->shot_start_ms_;
  const uint8_t step = this->shot_start_step_;
  if (step <= 3) {
    if (since < (step - 1) * CMD_SPACING_MS)
      return;
    if (!this->send_command_(step == 1 ? CMD_STOP_TIMER : CMD_TARE_AND_START)) {
      this->shot_start_step_ = 0;  // disconnected: the shot has no weight anyway
      return;
    }
    if (step == 3)
      ESP_LOGI(TAG, "Shot start: stop, tare + start timer sent");
    this->shot_start_step_++;
    return;
  }
  if (since < CHECK_AFTER_MS)
    return;
  this->shot_start_step_ = 0;
  const float w = this->weight();
  if (std::isnan(w))
    ESP_LOGW(TAG, "Shot start: no reading from the scale to check the tare");
  else if (std::fabs(w) > TARE_ZERO_G)
    ESP_LOGW(TAG, "Shot start: scale reads %.1f g, the tare didn't take (counting on from there)", w);
  else
    ESP_LOGI(TAG, "Shot start: scale tared (%.1f g)", w);
}

bool BookooScale::send_command_(uint8_t cmd, uint8_t d1, uint8_t d2) {
  if (!this->connected_ || this->command_handle_ == 0)
    return false;
  uint8_t buf[6] = {PRODUCT, TYPE_COMMAND, cmd, d1, d2, 0};
  buf[5] = buf[0] ^ buf[1] ^ buf[2] ^ buf[3] ^ buf[4];
  auto err = esp_ble_gattc_write_char(this->parent()->get_gattc_if(), this->parent()->get_conn_id(),
                                      this->command_handle_, sizeof(buf), buf, ESP_GATT_WRITE_TYPE_NO_RSP,
                                      ESP_GATT_AUTH_REQ_NONE);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Command 0x%02X failed: %d", cmd, err);
    return false;
  }
  return true;
}

void BookooScale::set_connected_(bool c) {
  this->connected_ = c;
  if (!c) {
    this->weight_ = NAN;
    this->flow_ = NAN;
  }
  this->publish_status_();
}

// One plain-language line for the web page / HA: is the scale ready for the next shot?
void BookooScale::publish_status_() {
  if (this->status_sensor_ == nullptr)
    return;
  std::string s;
  if (!this->in_use_) {
    s = "Not in use";
  } else if (!this->connected_) {
    s = "Not connected";
  } else if (std::isnan(this->weight())) {
    s = "Connected, no data";
  } else if (this->battery_ >= 0 && this->battery_ <= this->low_battery_) {
    s = "Ready · battery low (" + std::to_string(this->battery_) + " %)";
  } else {
    s = "Ready";
  }
  if (s != this->status_) {
    this->status_ = s;
    this->status_sensor_->publish_state(s);
  }
}

void BookooScale::dump_config() {
  ESP_LOGCONFIG(TAG, "Bookoo scale:\n  Name prefix: %s\n  Address: %s", this->name_prefix_.c_str(),
                this->address_found_ ? this->parent()->address_str() : "(searching)");
  LOG_SENSOR("  ", "Weight", this->weight_sensor_);
  LOG_SENSOR("  ", "Flow", this->flow_sensor_);
}

}  // namespace bookoo_scale
}  // namespace esphome
