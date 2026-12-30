#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <esp_heap_caps.h>
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/core/preferences.h"

namespace esphome {
namespace shot_log {

static const char *const SL_TAG = "shot_log";
static const uint8_t SHOT_LOG_SIZE = 20;   // shots kept (each record also stays in RAM)
static const uint8_t BLOCK = 20;           // records per flash block (a save rewrites one block)
static const uint8_t BLOCKS = SHOT_LOG_SIZE / BLOCK;
static const uint16_t NONE16 = 0xFFFF;
static const uint8_t NONE8 = 0xFF;
// Trace samples per shot, every TRACE_DS. With a boiler probe: 15 s before the shot, and 130 s for it and 30 s
// of recovery. The sizes are part of the stored layout: a build without a probe keeps its shots only if they
// don't change.
#ifdef USE_SHOT_LOG_TEMPERATURE
static const uint16_t TRACE_MAX = 290;
static const uint32_t RECOVERY_MS = 30000;
static const uint8_t TRACE_SERIES = 5;
#else
static const uint16_t TRACE_MAX = 200;
static const uint32_t RECOVERY_MS = 0;
static const uint8_t TRACE_SERIES = 3;
#endif
static const uint32_t FINAL_WEIGHT_MS = 20000;  // a shot is written this long after its end at the latest
static const int16_t NONE_S16 = INT16_MIN;
static const uint32_t LIVE_N = 0xFFFFFFFFu;  // /shot_trace.json?n=live: the shot running now
static const uint8_t TRACE_DS = 5;       // 0.5 s per sample, so 100 s per shot
static const uint8_t TRACE_MARKS = 10;   // phase changes kept per shot

struct ShotRecord {
  uint32_t number;       // shot number since the log was cleared
  uint32_t start;        // unix time of the button press, 0 = clock not set yet
  uint16_t duration_ds;  // button press -> last pump stroke, 0.1 s
  uint16_t pi_ds;        // machine's own pre-infusion before the ESP32 took over, 0.1 s (NONE16 = no handover)
  uint16_t grams_dg;     // output weight in the cup once the drips stopped, 0.1 g (NONE16 = no scale)
  uint16_t stop_dg;      // weight when the pump stopped, 0.1 g (NONE16 = no scale)
  uint16_t handover_dg;  // weight when the ESP32 took over (machine PI output), 0.1 g (NONE16 = none)
  uint8_t avg_power;     // average raw pump power while the ESP32 was in control, % (NONE8 = none)
  uint8_t min_power;     // Minimum pump power setting at the time, %
  char profile[24];
  char stages[112];      // grams per stage, e.g. "Machine PI:2.1|Soak:2.0|Extraction:28.4"
  char triggers[96];     // how steps ended, e.g. "Soak 3.2g 6.1s, Peak max 12s" (labels on the shot's graph)
};

struct ShotLogHeader {
  uint32_t total;  // shots recorded since the log was cleared
  uint8_t head;    // next slot to write
  uint8_t count;   // valid records
  uint8_t pad[2];
};
struct ShotLogBlock {
  ShotRecord r[BLOCK];
};

// Pump power, scale flow, estimated pressure and temperature every 0.5 s from the start, plus the
// phase changes. One flash entry per history slot, read only when a shot's graph is opened.
struct ShotTrace {
  uint32_t number;                 // the shot this belongs to (0 = none)
  uint16_t n;                      // samples
  uint8_t marks;
  uint8_t pad;
  uint8_t power[TRACE_MAX];        // raw %, NONE8 = none
  uint8_t flow[TRACE_MAX];         // 0.05 g/s
  uint8_t bar[TRACE_MAX];          // 0.1 bar
  uint16_t mark_ds[TRACE_MARKS];   // 0.1 s from the press
  char mark_names[120];            // '|'-separated
#ifdef USE_SHOT_LOG_TEMPERATURE     // last, so builds without it keep reading their stored shots
  uint16_t temp[TRACE_MAX];        // 0.1 C as displayed, NONE16 = none
  uint8_t heat[TRACE_MAX];         // heater power, %
  uint16_t lead;                   // samples from before the shot
  int16_t target, offset;          // 0.1 C, NONE_S16 = none
  int16_t shot_heating;            // %
#endif
};

/// Ring buffer of the last SHOT_LOG_SIZE shots, saved to flash after each shot: a small header plus
/// BLOCKS blocks of BLOCK records, so a new shot rewrites only the header and one block.
/// Web: GET /shots.json?offset=0&limit=20 (newest first, paged: responses are built in RAM),
/// GET /shot_trace.json?n=<shot> (or n=live: the shot running now), POST /shots/clear.
class ShotLog : public AsyncWebHandler, public Component {
 public:
  explicit ShotLog(web_server_base::WebServerBase *base) : base_(base) {}

  void setup() override {
    this->hpref_ = global_preferences->make_preference<ShotLogHeader>(fnv1_hash("shot_log_h"), true);
    for (uint8_t b = 0; b < BLOCKS; b++)
      this->bpref_[b] = global_preferences->make_preference<ShotLogBlock>(
          fnv1_hash(std::string("shot_log_b") + std::to_string(b)), true);
    if (this->hpref_.load(&this->hdr_) && this->hdr_.count <= SHOT_LOG_SIZE && this->hdr_.head < SHOT_LOG_SIZE) {
      memset(this->r_, 0, sizeof(this->r_));
      for (uint8_t b = 0; this->hdr_.count > 0 && b < BLOCKS; b++)
        if (!this->bpref_[b].load(reinterpret_cast<ShotLogBlock *>(&this->r_[b * BLOCK])))
          memset(&this->r_[b * BLOCK], 0, sizeof(ShotLogBlock));
    } else {
      memset(&this->hdr_, 0, sizeof(this->hdr_));
      memset(this->r_, 0, sizeof(this->r_));
    }
    ESP_LOGI(SL_TAG, "Shot history: %u shots stored (max %u), %u total", (unsigned) this->hdr_.count,
             (unsigned) SHOT_LOG_SIZE, (unsigned) this->hdr_.total);
    this->base_->init();
    this->base_->add_handler(this);
  }
  float get_setup_priority() const override { return setup_priority::WIFI - 1.0f; }

  void on_safe_shutdown() override { this->store_(); }  // a restart or an update

  // Flash is only touched from the main loop: a web request for a trace waits for this.
  void loop() override {
    if (this->clear_req_.exchange(false))
      this->clear();
    if (this->unsaved_ && millis() - this->recorded_at_ >= std::max(RECOVERY_MS, FINAL_WEIGHT_MS)) {
      this->store_();
      global_preferences->sync();  // nothing is running: write it now rather than at the next flash_write_interval
    }
    const uint32_t want = this->want_n_.load();
    if (want == 0 || this->ready_.load())
      return;
    this->served_.number = 0;
    if (want == LIVE_N) {
      if (this->tracing_) {  // the shot running now, so far (for a page opened mid-shot)
        this->served_ = this->tr_;
        this->served_.number = LIVE_N;
      }
    } else if (this->tracing_ == false && this->tr_.number == want) {
      this->served_ = this->tr_;  // the newest shot is still in RAM
    } else {
      for (uint8_t k = 0; k < this->hdr_.count; k++) {
        const uint8_t i = (this->hdr_.head + SHOT_LOG_SIZE - 1 - k) % SHOT_LOG_SIZE;
        if (this->r_[i].number != want)
          continue;
        if (!this->trace_pref_(i).load(&this->served_) || this->served_.number != want)
          this->served_.number = 0;
        break;
      }
    }
    this->ready_.store(true);
  }

  /// Trace recording: begin at the button press, sample every 0.5 s, mark each phase change.
  /// record() stores it with the shot.
  void trace_begin() {
    this->store_();
    memset(&this->tr_, 0, sizeof(this->tr_));
    this->stages_.clear();
    this->stage_.clear();
    this->tr_start_ = millis();
    this->tracing_ = true;
  }
  /// One second of the boiler from before the shot, oldest first, right after trace_begin().
  void trace_lead(float temp, float heat) {
#ifdef USE_SHOT_LOG_TEMPERATURE
    for (int k = 0; k < 1000 / (TRACE_DS * 100); k++)
      this->trace_sample(NAN, NAN, NAN, temp, heat);
    this->tr_.lead = this->tr_.n;
#endif
  }
  /// The settings the shot was made with, NAN = none. Before record().
  void trace_settings(float target, float offset, float shot_heating) {
#ifdef USE_SHOT_LOG_TEMPERATURE
    auto enc = [](float v, float scale) { return std::isnan(v) ? NONE_S16 : (int16_t) lroundf(v * scale); };
    this->tr_.target = enc(target, 10);
    this->tr_.offset = enc(offset, 10);
    this->tr_.shot_heating = enc(shot_heating, 1);
#endif
  }
  /// After record(): the graph goes on for RECOVERY_MS.
  bool recovering() const { return this->unsaved_ && millis() - this->recorded_at_ < RECOVERY_MS; }
  void trace_sample(float power, float flow, float bar, float temp, float heat) {
    if (!(this->tracing_ || this->recovering()) || this->tr_.n >= TRACE_MAX)
      return;
    const uint16_t i = this->tr_.n++;
    this->tr_.power[i] = enc_(power, 1.0f);
    this->tr_.flow[i] = enc_(flow, 20.0f);
    this->tr_.bar[i] = enc_(bar, 10.0f);
#ifdef USE_SHOT_LOG_TEMPERATURE
    this->tr_.temp[i] = std::isnan(temp) ? NONE16 : to16_(temp * 10.0f);
    this->tr_.heat[i] = enc_(heat, 1.0f);
#endif
  }
  void trace_mark(const char *name) {
    if (!this->tracing_ || this->tr_.marks >= TRACE_MARKS)
      return;
    char *names = this->tr_.mark_names;
    size_t len = strlen(names);
    if (len + strlen(name) + 2 > sizeof(this->tr_.mark_names))
      return;
    if (this->tr_.marks > 0)
      names[len++] = '|';
    for (const char *c = name; *c; c++)
      names[len++] = *c == '|' ? '/' : *c;
    names[len] = 0;
    this->tr_.mark_ds[this->tr_.marks++] = to16_((millis() - this->tr_start_) / 100.0f);
  }

  /// A new stage (phase) started with `w` grams in the cup (NAN = no scale). Closes the previous one.
  void stage_change(const char *name, float w) {
    if (!this->tracing_)
      return;
    this->close_stage_(w);
    this->stage_ = strcmp(name, "Machine pre-infusion") == 0 ? "Machine PI" : std::string(name).substr(0, 20);
    this->stage_w0_ = std::isnan(w) && this->stages_.empty() ? 0.0f : w;  // tared at the press
  }

  /// Drop the shot being traced without logging it (a flush).
  void trace_discard() {
    this->tracing_ = false;
    this->stages_.clear();
    this->stage_.clear();
  }

  /// Add a finished shot. NaN = unknown for pi_s, avg_power and the grams.
  void record(uint32_t start, float duration_s, float pi_s, float avg_power, float min_power, float grams,
              float handover_grams, const std::string &profile, const std::string &triggers) {
    const uint8_t slot = this->hdr_.head;
    ShotRecord &s = this->r_[slot];
    memset(&s, 0, sizeof(s));
    s.number = ++this->hdr_.total;
    s.start = start;
    s.duration_ds = to16_(duration_s * 10.0f);
    s.pi_ds = std::isnan(pi_s) ? NONE16 : to16_(pi_s * 10.0f);
    s.grams_dg = std::isnan(grams) ? NONE16 : to16_(grams * 10.0f);  // replaced by set_final_grams
    s.stop_dg = s.grams_dg;
    s.handover_dg = std::isnan(handover_grams) ? NONE16 : to16_(handover_grams * 10.0f);
    s.avg_power = std::isnan(avg_power) ? NONE8 : (uint8_t) lroundf(clamp(avg_power, 0.0f, 100.0f));
    s.min_power = std::isnan(min_power) ? 0 : (uint8_t) lroundf(clamp(min_power, 0.0f, 100.0f));
    strncpy(s.profile, profile.c_str(), sizeof(s.profile) - 1);
    if (this->tracing_)
      this->close_stage_(grams);
    if (this->stages_.size() >= sizeof(s.stages))
      this->stages_ = this->stages_.substr(0, sizeof(s.stages) - 4) + "...";
    strncpy(s.stages, this->stages_.c_str(), sizeof(s.stages) - 1);
    this->stages_.clear();
    this->stage_.clear();
    strncpy(s.triggers, triggers.c_str(), sizeof(s.triggers) - 1);
    if (triggers.size() >= sizeof(s.triggers))
      memcpy(s.triggers + sizeof(s.triggers) - 4, "...", 4);
    this->hdr_.head = (this->hdr_.head + 1) % SHOT_LOG_SIZE;
    if (this->hdr_.count < SHOT_LOG_SIZE)
      this->hdr_.count++;
    this->tracing_ = false;
    this->tr_.number = s.number;
    this->slot_ = slot;
    this->recorded_at_ = millis();
    this->unsaved_ = true;
    if (RECOVERY_MS == 0 && std::isnan(grams))
      this->store_();  // no recovery and no final weight to wait for
    ESP_LOGI(SL_TAG, "Shot #%u logged: %s, %.1f s", (unsigned) s.number, s.profile, duration_s);
  }

  /// Set the settled (final) weight of the newest shot, if it is still shot `number`.
  void set_final_grams(uint32_t number, float grams) {
    if (this->hdr_.count == 0 || std::isnan(grams))
      return;
    const uint8_t slot = (this->hdr_.head + SHOT_LOG_SIZE - 1) % SHOT_LOG_SIZE;
    ShotRecord &s = this->r_[slot];
    if (s.number != number)
      return;
    s.grams_dg = to16_(grams * 10.0f);
    if (!this->unsaved_)
      this->save_block_(slot / BLOCK);
    else if (RECOVERY_MS == 0)
      this->store_();
    ESP_LOGI(SL_TAG, "Shot #%u output: %.1f g in the cup (%.1f g at stop)", (unsigned) number, grams,
             s.stop_dg == NONE16 ? NAN : s.stop_dg / 10.0f);
  }
  uint32_t total() const { return this->hdr_.total; }

  /// Only the header is written (count 0): the blocks' old records are never read again and are
  /// overwritten by new shots. Writing all blocks at once ran the heap out (each save queues a copy).
  void clear() {
    this->unsaved_ = false;
    memset(&this->hdr_, 0, sizeof(this->hdr_));
    memset(this->r_, 0, sizeof(this->r_));
    this->hpref_.save(&this->hdr_);
    ESP_LOGI(SL_TAG, "Shot history cleared");
  }

  bool canHandle(AsyncWebServerRequest *request) const override {
    char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
    const StringRef url = request->url_to(url_buf);
    if (request->method() == HTTP_GET)
      return url == "/shots.json" || url == "/shot_trace.json";
    if (request->method() == HTTP_POST)
      return url == "/shots/clear";
    return false;
  }

  void handleRequest(AsyncWebServerRequest *request) override {
    if (request->method() == HTTP_POST) {
      this->clear_req_ = true;  // done in loop(): flash is only touched from the main loop
      request->send(200, "application/json", "{\"ok\":true}");
      return;
    }
    char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
    if (request->url_to(url_buf) == "/shot_trace.json") {
      this->send_trace_(request);
      return;
    }
    unsigned offset = 0, limit = BLOCK;
    const std::string o = request->arg("offset"), l = request->arg("limit");
    if (!o.empty())
      offset = (unsigned) strtoul(o.c_str(), nullptr, 10);
    if (!l.empty())
      limit = (unsigned) strtoul(l.c_str(), nullptr, 10);
    if (limit == 0 || limit > BLOCK)
      limit = BLOCK;  // keep responses small: the web server builds them in RAM
    const std::string body = this->to_json_(offset, limit);
    request->send(200, "application/json", body.c_str());
  }

 protected:
  // The newest shot is written to flash once, when it is complete.
  void store_() {
    if (!this->unsaved_)
      return;
    this->unsaved_ = false;
    this->save_block_(this->slot_ / BLOCK);
    this->hpref_.save(&this->hdr_);
    this->trace_pref_(this->slot_).save(&this->tr_);
  }
  void save_block_(uint8_t b) { this->bpref_[b].save(reinterpret_cast<ShotLogBlock *>(&this->r_[b * BLOCK])); }

  // "name:grams" for the stage that just ended, if the scale gave both weights.
  void close_stage_(float w) {
    if (!this->stage_.empty() && !std::isnan(w) && !std::isnan(this->stage_w0_)) {
      char g[16];
      snprintf(g, sizeof(g), ":%.1f", std::max(0.0f, w - this->stage_w0_));
      if (!this->stages_.empty())
        this->stages_ += '|';
      this->stages_ += this->stage_ + g;
    }
    this->stage_.clear();
  }

  ESPPreferenceObject trace_pref_(uint8_t slot) {
    return global_preferences->make_preference<ShotTrace>(
        fnv1_hash(std::string("shot_trace_") + std::to_string(slot)), true);
  }
  static uint8_t enc_(float v, float scale) {
    if (std::isnan(v))
      return NONE8;
    const float x = v * scale;
    return x <= 0 ? 0 : x >= 254.0f ? 254 : (uint8_t) lroundf(x);
  }
  // ,"key":[...] with `none` as null, or nothing if all are. Values are stored multiplied by `scale`.
  template<typename T> static void arr_(std::string &o, const char *key, const T *a, uint16_t n, T none, float scale, int dec) {
    if (std::all_of(a, a + n, [none](T v) { return v == none; }))
      return;
    o += ",\"";
    o += key;
    o += "\":[";
    for (uint16_t i = 0; i < n; i++) {
      if (i)
        o += ',';
      val_(o, a[i], none, scale, dec);
    }
    o += ']';
  }
  static void val_(std::string &o, uint16_t v, uint16_t none, float scale, int dec) {
    char buf[12];
    snprintf(buf, sizeof(buf), "%.*f", dec, v / scale);
    o += v == none ? "null" : buf;
  }
  // ,"key":value, or nothing without one.
  static void setting_(std::string &o, const char *key, int16_t v, float scale) {
    char buf[40];
    snprintf(buf, sizeof(buf), ",\"%s\":%.1f", key, v / scale);
    if (v != NONE_S16)
      o += buf;
  }
  // "key":value, or null, and a comma.
  static void field_(std::string &o, const char *key, uint16_t v, uint16_t none, float scale, int dec) {
    o += '"';
    o += key;
    o += "\":";
    val_(o, v, none, scale, dec);
    o += ',';
  }
  // Runs in the web server's task: ask the main loop for the trace and wait for it (max 2 s).
  void send_trace_(AsyncWebServerRequest *request) {
    const std::string arg = request->arg("n");
    const uint32_t n = arg == "live" ? LIVE_N : (uint32_t) strtoul(arg.c_str(), nullptr, 10);
    if (n == 0) {
      request->send(400, "application/json", "{\"error\":\"n missing\"}");
      return;
    }
    while (this->want_n_.load() != 0)  // one request at a time
      delay(10);
    this->ready_.store(false);
    this->want_n_.store(n);
    for (int i = 0; i < 200 && !this->ready_.load(); i++)
      delay(10);
    // One allocation: growing the string needs a free block twice its size. Failing to get it would restart the ESP32.
    const size_t size = 500 + TRACE_SERIES * 6 * this->served_.n;
    if (heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < size + 2048) {
      this->ready_.store(false);
      this->want_n_.store(0);
      request->send(503, "application/json", "{\"error\":\"not enough memory\"}");
      return;
    }
    std::string o;
    o.reserve(size);
    o += "{\"n\":" + std::to_string(n);
    if (!this->ready_.load() || this->served_.number != n) {
      o += ",\"none\":true}";
    } else {
      const ShotTrace &t = this->served_;
      o += ",\"dt\":0.5";
      arr_(o, "power", t.power, t.n, NONE8, 1.0f, 0);
      arr_(o, "flow", t.flow, t.n, NONE8, 20.0f, 2);
      arr_(o, "bar", t.bar, t.n, NONE8, 10.0f, 1);
#ifdef USE_SHOT_LOG_TEMPERATURE
      arr_(o, "temp", t.temp, t.n, NONE16, 10.0f, 1);
      arr_(o, "heat", t.heat, t.n, NONE8, 1.0f, 0);
      char info[96];
      snprintf(info, sizeof(info), ",\"lead\":%u,\"more\":%s", t.lead,
               this->recovering() && this->tr_.number == n ? "true" : "false");
      o += info;
      setting_(o, "target", t.target, 10);
      setting_(o, "offset", t.offset, 10);
      setting_(o, "shot_heating", t.shot_heating, 1);
#endif
      o += ",\"marks\":[";
      const char *p = t.mark_names;
      for (uint8_t m = 0; m < t.marks; m++) {
        const char *e = strchr(p, '|');
        const std::string name = e ? std::string(p, e - p) : std::string(p);
        char buf[16];
        snprintf(buf, sizeof(buf), "%s[%.1f,", m ? "," : "", t.mark_ds[m] / 10.0f);
        o += buf;
        str_(o, name.c_str());
        o += ']';
        p = e ? e + 1 : p + strlen(p);
      }
      o += "]}";
    }
    this->ready_.store(false);
    this->want_n_.store(0);
    request->send(200, "application/json", o.c_str());
  }
  static uint16_t to16_(float v) {
    if (!(v > 0))
      return 0;
    return v >= 65534.0f ? 65534 : (uint16_t) lroundf(v);
  }
  static void str_(std::string &o, const char *s) {
    o += '"';
    for (; *s; s++) {
      if (*s == '"' || *s == '\\') {
        o += '\\';
        o += *s;
      } else if ((unsigned char) *s >= 0x20) {
        o += *s;
      }
    }
    o += '"';
  }
  std::string to_json_(unsigned offset, unsigned limit) const {
    std::string o;
    const unsigned count = this->hdr_.count, rows = offset < count ? std::min(limit, count - offset) : 0;
    o.reserve(160 + 400 * rows);  // one allocation (see send_trace_)
    o += "{\"total\":" + std::to_string(this->hdr_.total) + ",\"count\":" +
                    std::to_string(this->hdr_.count) + ",\"max\":" + std::to_string(SHOT_LOG_SIZE) +
                    ",\"offset\":" + std::to_string(offset) + ",\"shots\":[";
    for (unsigned k = offset; k < this->hdr_.count && k < offset + limit; k++) {
      const uint8_t i = (this->hdr_.head + SHOT_LOG_SIZE - 1 - k) % SHOT_LOG_SIZE;  // newest first
      const ShotRecord &s = this->r_[i];
      if (k > offset)
        o += ',';
      char buf[160];
      snprintf(buf, sizeof(buf), "{\"n\":%u,\"t\":%u,\"d\":%.1f,", (unsigned) s.number, (unsigned) s.start,
               s.duration_ds / 10.0f);
      o += buf;
      field_(o, "pi", s.pi_ds, NONE16, 10.0f, 1);
      field_(o, "g", s.grams_dg, NONE16, 10.0f, 1);
      field_(o, "gs", s.stop_dg, NONE16, 10.0f, 1);
      field_(o, "gh", s.handover_dg, NONE16, 10.0f, 1);
      field_(o, "avg", s.avg_power, NONE8, 1.0f, 0);
      o += "\"min\":" + std::to_string(s.min_power) + ",\"p\":";
      str_(o, s.profile);
      o += ",\"st\":";
      str_(o, s.stages);
      o += ",\"tr\":";
      str_(o, s.triggers);
      o += '}';
    }
    o += "]}";
    return o;
  }

  web_server_base::WebServerBase *base_;
  ESPPreferenceObject hpref_;
  ESPPreferenceObject bpref_[BLOCKS];
  ShotLogHeader hdr_{};
  ShotRecord r_[SHOT_LOG_SIZE]{};
  ShotTrace tr_{};      // being recorded, then the newest shot's
  ShotTrace served_{};  // the one a web request asked for
  uint32_t tr_start_{0};
  bool tracing_{false};
  bool unsaved_{false};  // the newest shot, in tr_ and r_[slot_], is not in flash yet
  uint8_t slot_{0};
  uint32_t recorded_at_{0};
  std::atomic<bool> clear_req_{false};
  std::atomic<uint32_t> want_n_{0};
  std::atomic<bool> ready_{false};
  std::string stages_;  // finished stages of the shot being recorded
  std::string stage_;   // the current one
  float stage_w0_{NAN};
};

}  // namespace shot_log
}  // namespace esphome
