#pragma once

#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <strings.h>
#include <string>
#include <vector>
#include "esphome/components/select/select.h"
#include "esphome/components/text/text.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/core/preferences.h"
#include "profile_parser.h"
#include "profile_recommend.h"
#include "profile_runner.h"

namespace esphome {
namespace shot_profiles {

static const char *const SP_TAG = "shot_profiles";
static const size_t RECIPE_MAX = 255;
static const size_t PROFILE_NAME_MAX = 32;

class ShotProfileSelect;

/// "Profile recipe" text entity: shows and edits the recipe of the selected profile.
class ProfileRecipeText : public text::Text {
 public:
  void set_parent(ShotProfileSelect *p) { this->parent_ = p; }

 protected:
  void control(const std::string &value) override;
  ShotProfileSelect *parent_{nullptr};
};

/// "Profile name" text entity: shows and renames the selected profile ("" = its default name).
class ProfileNameText : public text::Text {
 public:
  void set_parent(ShotProfileSelect *p) { this->parent_ = p; }

 protected:
  void control(const std::string &value) override;
  ShotProfileSelect *parent_{nullptr};
};

/// The "Shot profile" dropdown. Every profile is a text recipe (profile_parser.h) that can be
/// edited live in "Profile recipe"; edits are saved to flash. YAML gives each one's default.
class ShotProfileSelect : public select::Select, public Component {
 public:
  void add_profile(const char *default_name, const char *default_recipe) {
    this->default_name_.emplace_back(default_name);
    this->default_.emplace_back(default_recipe);
    this->recipe_.emplace_back(default_recipe);
    this->steps_.emplace_back();
    this->status_.emplace_back();
  }
  void set_recipe_text(ProfileRecipeText *t) { this->recipe_text_ = t; }
  void set_name_text(ProfileNameText *t) { this->name_text_ = t; }
  void set_status_sensor(text_sensor::TextSensor *s) { this->status_sensor_ = s; }
  void set_recommendation(text_sensor::TextSensor *s, float dose) {
    this->rec_sensor_ = s;
    this->dose_ = dose;
  }
  void set_initial_index(size_t i) { this->initial_index_ = i; }
  void set_manual_index(size_t i) { this->manual_index_ = (int) i; }
  void set_restore(bool r) { this->restore_ = r; }
  void set_machine(const char *name, float typical_pi_s, const char *pump) {
    this->machine_name_ = name;
    this->machine_pi_s_ = typical_pi_s;
    this->pump_model_ = pump;
  }

  /// Index of the profile whose YAML (default) name this is, even if renamed; -1 if none.
  int default_index(const std::string &default_name) const {
    for (size_t i = 0; i < this->default_name_.size(); i++)
      if (this->default_name_[i] == default_name)
        return (int) i;
    return -1;
  }

  /// A flush is pending: after the next shot, back to profile `i` (-1 = none). For /profiles.json.
  void set_flush_to(int i) { this->flush_to_ = i; }

  /// True when the dropdown is on the manual entry (power comes from a slider, not a profile).
  bool is_manual() const {
    const auto idx = this->active_index();
    return this->manual_index_ >= 0 && idx.has_value() && (int) *idx == this->manual_index_;
  }

  void setup() override {
    // Names: fixed buffers, so the dropdown's option pointers stay valid across renames.
    const size_t n = this->default_name_.size();
    this->name_buf_.reset(new char[n * (PROFILE_NAME_MAX + 1)]());
    this->name_prefs_.resize(n);
    for (size_t i = 0; i < n; i++) {
      this->set_name_buf_(i, this->default_name_[i]);
      if (this->is_manual_index_(i))
        continue;
      this->name_prefs_[i] =
          global_preferences->make_preference<NameBuf>(fnv1_hash("name:" + this->default_name_[i]), true);
      NameBuf nb{};
      if (this->name_prefs_[i].load(&nb)) {
        nb.s[PROFILE_NAME_MAX] = '\0';
        if (nb.s[0] != '\0' && this->name_free_(nb.s, i))
          this->set_name_buf_(i, nb.s);
      }
    }
    this->apply_options_();

    this->prefs_.resize(this->recipe_.size());
    for (size_t i = 0; i < this->recipe_.size(); i++) {
      if (this->is_manual_index_(i))
        continue;
      this->prefs_[i] = global_preferences->make_preference<RecipeBuf>(this->key_(i), true);
      RecipeBuf buf{};
      if (this->prefs_[i].load(&buf)) {  // an edited recipe (may be "" = emptied on purpose)
        buf.s[RECIPE_MAX] = '\0';
        const std::string saved = buf.s;
        std::string err;
        std::vector<Step> steps;
        if (ProfileParser::parse(saved, steps, err) || err == "empty")
          this->recipe_[i] = saved;
        else
          ESP_LOGW(SP_TAG, "%s: saved recipe invalid (%s), using the default", this->option_at(i), err.c_str());
      }
      this->load_(i, this->recipe_[i]);
    }

    size_t index = this->initial_index_;
    if (this->restore_) {
      this->sel_pref_ = global_preferences->make_preference<uint32_t>(fnv1_hash("shot_profile_sel"), true);
      uint32_t h;
      if (this->sel_pref_.load(&h)) {
        for (size_t i = 0; i < this->recipe_.size(); i++)
          if (fnv1_hash(this->default_name_[i]) == h)
            index = i;
      }
    }
    this->publish_state(index);
    this->show_selected_();
  }

  void dump_config() override {
    ESP_LOGCONFIG(SP_TAG, "Shot profiles: %u (restore: %s)", (unsigned) this->recipe_.size(), YESNO(this->restore_));
    for (size_t i = 0; i < this->recipe_.size(); i++)
      ESP_LOGCONFIG(SP_TAG, "  %s: %s", this->option_at(i),
                    this->is_manual_index_(i) ? "(manual)" : this->status_[i].c_str());
  }

  // After the preferences backend, before the web server.
  float get_setup_priority() const override { return setup_priority::PROCESSOR; }

  // ---- Editing ---------------------------------------------------------------------------
  /// New recipe for the selected profile, from "Profile recipe".
  void set_selected_recipe(const std::string &value) {
    const auto idx = this->active_index();
    if (!idx.has_value())
      return;
    const size_t i = *idx;
    if (this->is_manual_index_(i)) {
      this->publish_editor_("");
      this->publish_status_("Manual has no recipe: use the Manual power slider");
      return;
    }
    std::string v = value;
    if (v.size() > RECIPE_MAX)
      v.resize(RECIPE_MAX);
    std::vector<Step> steps;
    std::string err;
    if (ProfileParser::parse(v, steps, err) || err == "empty") {
      this->recipe_[i] = v;
      this->save_(i);
      this->load_(i, v);
      ESP_LOGI(SP_TAG, "%s: new recipe saved: %s", this->option_at(i), this->status_[i].c_str());
      this->show_selected_();
    } else {
      // Keep the saved recipe; leave the typed text in the box so it can be fixed.
      this->publish_editor_(v);
      this->publish_status_("ERROR " + err + " (still using the saved recipe)");
      ESP_LOGW(SP_TAG, "%s: recipe not saved: %s", this->option_at(i), err.c_str());
    }
  }

  /// New name for the selected profile, from "Profile name". Empty = back to its default name.
  void set_selected_name(const std::string &value) {
    const auto idx = this->active_index();
    if (!idx.has_value())
      return;
    const size_t i = *idx;
    if (this->is_manual_index_(i)) {
      this->publish_status_("Manual can't be renamed");
      this->show_selected_();
      return;
    }
    std::string v = value;
    for (auto &c : v)
      if ((unsigned char) c < 0x20)
        c = ' ';
    while (!v.empty() && v.back() == ' ')
      v.pop_back();
    while (!v.empty() && v.front() == ' ')
      v.erase(0, 1);
    if (v.size() > PROFILE_NAME_MAX)
      v.resize(PROFILE_NAME_MAX);
    if (v.empty())
      v = this->default_name_[i];
    if (v == this->option_at(i)) {
      this->show_selected_();
      return;
    }
    if (!this->name_free_(v.c_str(), i)) {
      this->show_selected_();
      this->publish_status_("ERROR another profile is already called " + v);
      return;
    }
    this->set_name_buf_(i, v);
    this->apply_options_();
    NameBuf nb{};
    if (v != this->default_name_[i])
      strncpy(nb.s, v.c_str(), PROFILE_NAME_MAX);
    this->name_prefs_[i].save(&nb);
    ESP_LOGI(SP_TAG, "%s renamed to %s", this->default_name_[i].c_str(), v.c_str());
    this->publish_state(i);
    this->show_selected_();
  }

  // ---- Running a shot --------------------------------------------------------------------
  /// Called at the handover: freezes the selected profile for this shot.
  void start_shot() {
    const auto idx = this->active_index();
    static const std::vector<Step> NONE;
    this->runner_.start(idx.has_value() && *idx < this->steps_.size() ? this->steps_[*idx] : NONE);
  }
  /// Pump power (% of full, 0..100) at t s after the handover. weight = net cup g, flow = g/s (NAN = no scale).
  float run(float t, float weight, float flow) {
    const float p = this->runner_.update(t, weight, flow);
    const std::string ev = this->runner_.take_event();
    if (!ev.empty())
      ESP_LOGI(SP_TAG, "%s", ev.c_str());
    return p;
  }
  const char *run_step_name() const { return this->runner_.step_name(); }
  std::string run_notes() const { return this->runner_.notes(); }
  /// Power of the selected profile's first step (preloaded before the handover).
  float first_power() const {
    const auto idx = this->active_index();
    if (!idx.has_value() || *idx >= this->steps_.size() || this->steps_[*idx].empty())
      return 100.0f;
    return this->steps_[*idx].front().start;
  }

  /// All profiles as JSON, for the web page (served at /profiles.json), written into o (cleared first).
  void to_json(std::string &o) const {
    o.clear();
    o += "{\"machine\":";
    json_str_(o, this->machine_name_);
    char pi[32];
    snprintf(pi, sizeof(pi), ",\"machine_pi\":%.1f", this->machine_pi_s_);
    o += pi;
#ifdef USE_SHOT_LOG
    o += ",\"history\":true";  // the page shows the Live shot chart and Shot history
#endif
    o += ",\"pump\":";
    json_str_(o, this->pump_model_);
    o += ",\"active\":";
    const auto idx = this->active_index();
    o += idx.has_value() ? std::to_string(*idx) : std::string("-1");
    if (this->flush_to_ >= 0 && (size_t) this->flush_to_ < this->recipe_.size()) {
      o += ",\"flush_to\":";  // the profile a pending flush goes back to
      json_str_(o, this->option_at(this->flush_to_));
    }
    o += ",\"profiles\":[";
    for (size_t i = 0; i < this->recipe_.size(); i++) {
      if (i)
        o += ',';
      o += "{\"name\":";
      json_str_(o, this->option_at(i));
      if (this->default_name_[i] != this->option_at(i)) {
        o += ",\"default_name\":";
        json_str_(o, this->default_name_[i]);
      }
      if (this->is_manual_index_(i)) {
        o += ",\"kind\":\"manual\",\"steps\":[]}";
        continue;
      }
      o += ",\"kind\":\"profile\",\"recipe\":";
      json_str_(o, this->recipe_[i]);
      o += ",\"edited\":";
      if (this->recipe_[i] == this->default_[i]) {
        o += "false";
      } else {
        o += "true,\"default\":";  // the built-in recipe, for the page's "Restore original" button
        json_str_(o, this->default_[i]);
      }
      o += ",\"status\":";
      json_str_(o, this->status_[i]);
      o += ",\"rec\":";
      json_str_(o, ProfileRecommend::text(this->steps_[i], this->dose_));
      o += ",\"steps\":[";
      for (size_t k = 0; k < this->steps_[i].size(); k++) {
        const Step &s = this->steps_[i][k];
        if (k)
          o += ',';
        o += "{\"n\":";
        json_str_(o, s.name);
        char buf[96];
        snprintf(buf, sizeof(buf), ",\"s\":%.3f,\"a\":%.1f,\"b\":%.1f", s.seconds, s.start, s.end);
        o += buf;
        if (s.until != UNTIL_NONE) {
          o += ",\"u\":";
          json_str_(o, ProfileParser::until_str(s));
          snprintf(buf, sizeof(buf), ",\"m\":%.3f", s.cap());
          o += buf;
        }
        o += '}';
      }
      o += "]}";
    }
    o += "]}";
  }

 protected:
  struct RecipeBuf {
    char s[RECIPE_MAX + 1];
  };
  struct NameBuf {
    char s[PROFILE_NAME_MAX + 1];
  };

  char *name_ptr_(size_t i) const { return this->name_buf_.get() + i * (PROFILE_NAME_MAX + 1); }
  void set_name_buf_(size_t i, const std::string &v) {
    char *b = this->name_ptr_(i);
    strncpy(b, v.c_str(), PROFILE_NAME_MAX);
    b[PROFILE_NAME_MAX] = '\0';
  }
  /// No other profile has this name (case ignored).
  bool name_free_(const char *v, size_t self) const {
    for (size_t k = 0; k < this->default_name_.size(); k++)
      if (k != self && strcasecmp(this->name_ptr_(k), v) == 0)
        return false;
    return true;
  }
  void apply_options_() {
    FixedVector<const char *> opts;
    opts.init(this->default_name_.size());
    for (size_t i = 0; i < this->default_name_.size(); i++)
      opts.push_back(this->name_ptr_(i));
    this->traits.set_options(opts);
  }

  bool is_manual_index_(size_t i) const { return (int) i == this->manual_index_; }
  // Saved per slot (by its default name), so a rename keeps the recipe.
  uint32_t key_(size_t i) const { return fnv1_hash(std::string("recipe:") + this->default_name_[i]); }

  void save_(size_t i) {
    RecipeBuf buf{};
    strncpy(buf.s, this->recipe_[i].c_str(), RECIPE_MAX);
    this->prefs_[i].save(&buf);
  }

  void load_(size_t i, const std::string &value) {
    std::string err;
    std::vector<Step> steps;
    if (ProfileParser::parse(value, steps, err)) {
      float total = 0;
      for (const auto &s : steps)
        total += s.seconds;
      this->steps_[i] = std::move(steps);
      char buf[64];
      const unsigned n = this->steps_[i].size();
      if (total > 0)
        snprintf(buf, sizeof(buf), "OK, %u step%s, %.1f s", n, n == 1 ? "" : "s", total);
      else
        snprintf(buf, sizeof(buf), "OK, %u step%s", n, n == 1 ? "" : "s");
      this->status_[i] = buf;
    } else {
      // Only "empty" gets here (invalid text is never saved): runs at full power.
      this->steps_[i].clear();
      this->status_[i] = err == "empty" ? "empty: full power" : "ERROR " + err;
    }
  }

  void show_selected_() {
    const auto idx = this->active_index();
    if (!idx.has_value())
      return;
    if (this->name_text_ != nullptr)
      this->name_text_->publish_state(this->option_at(*idx));
    if (this->is_manual_index_(*idx)) {
      this->publish_editor_("");
      this->publish_status_("Manual: power comes from the Manual power slider");
    } else {
      this->publish_editor_(this->recipe_[*idx]);
      this->publish_status_(std::string(this->option_at(*idx)) + ": " + this->status_[*idx]);
    }
    if (this->rec_sensor_ != nullptr) {
      const std::string rec =
          this->is_manual_index_(*idx) ? std::string() : ProfileRecommend::text(this->steps_[*idx], this->dose_);
      if (!this->rec_sensor_->has_state() || this->rec_sensor_->state != rec)
        this->rec_sensor_->publish_state(rec);
    }
  }
  void publish_editor_(const std::string &v) {
    if (this->recipe_text_ != nullptr)
      this->recipe_text_->publish_state(v);
  }
  void publish_status_(std::string v) {
    if (this->status_sensor_ == nullptr)
      return;
    if (v.size() > 250)
      v.resize(250);
    this->status_sensor_->publish_state(v);
  }

  static void json_str_(std::string &o, const std::string &s) {
    o += '"';
    for (char c : s) {
      if (c == '"' || c == '\\') {
        o += '\\';
        o += c;
      } else if ((unsigned char) c < 0x20) {
        o += ' ';
      } else {
        o += c;
      }
    }
    o += '"';
  }

  void control(size_t index) override {
    this->publish_state(index);
    if (this->restore_ && this->flush_to_ < 0) {  // a flush is temporary: not written to flash
      const uint32_t h = fnv1_hash(this->default_name_[index]);
      this->sel_pref_.save(&h);
    }
    this->show_selected_();
  }

  std::vector<std::string> default_name_;
  std::unique_ptr<char[]> name_buf_;
  std::vector<ESPPreferenceObject> name_prefs_;
  ProfileNameText *name_text_{nullptr};
  std::vector<std::string> default_;
  std::vector<std::string> recipe_;
  std::vector<std::vector<Step>> steps_;
  std::vector<std::string> status_;
  std::vector<ESPPreferenceObject> prefs_;
  ProfileRecipeText *recipe_text_{nullptr};
  text_sensor::TextSensor *status_sensor_{nullptr};
  size_t initial_index_{0};
  int manual_index_{-1};
  bool restore_{true};
  std::string machine_name_{"Machine"};
  float machine_pi_s_{0};
  std::string pump_model_;
  ESPPreferenceObject sel_pref_;
  text_sensor::TextSensor *rec_sensor_{nullptr};
  int flush_to_{-1};
  float dose_{18};
  ProfileRunner runner_;
};

inline void ProfileNameText::control(const std::string &value) {
  if (this->parent_ != nullptr)
    this->parent_->set_selected_name(value);
}

inline void ProfileRecipeText::control(const std::string &value) {
  if (this->parent_ != nullptr)
    this->parent_->set_selected_recipe(value);
}

/// Serves GET /profiles.json on the device's web server (used by web/page.js).
class ProfilesHandler : public AsyncWebHandler, public Component {
 public:
  ProfilesHandler(web_server_base::WebServerBase *base, ShotProfileSelect *select) : base_(base), select_(select) {}

  bool canHandle(AsyncWebServerRequest *request) const override {
    if (request->method() != HTTP_GET)
      return false;
    char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
    return request->url_to(url_buf) == "/profiles.json";
  }
  // Runs in the web server's task. The main loop writes the JSON (so it never reads the profiles while
  // they change) into a buffer reserved at boot, while the heap is still in one piece: after hours of
  // uptime there may be no large free block left, and growing a fresh string there aborts the device.
  void handleRequest(AsyncWebServerRequest *request) override {
    while (this->want_.load())  // one request at a time
      delay(10);
    this->ready_.store(false);
    this->want_.store(true);
    for (int i = 0; i < 200 && !this->ready_.load(); i++)
      delay(10);
    if (this->ready_.load())
      request->send(200, "application/json", this->json_.c_str());
    else
      request->send(503, "application/json", "{\"error\":\"busy\"}");
    this->want_.store(false);
  }
  void setup() override {
    this->json_.reserve(JSON_RESERVE);
    this->base_->init();
    this->base_->add_handler(this);
  }
  void loop() override {
    if (this->want_.load() && !this->ready_.load()) {
      this->select_->to_json(this->json_);
      this->ready_.store(true);
    }
  }
  float get_setup_priority() const override { return setup_priority::WIFI - 1.0f; }

 protected:
  static constexpr size_t JSON_RESERVE = 6144;  // /profiles.json is ~4.5 KB with every profile in use
  web_server_base::WebServerBase *base_;
  ShotProfileSelect *select_;
  std::string json_;
  std::atomic<bool> want_{false}, ready_{false};
};

}  // namespace shot_profiles
}  // namespace esphome
