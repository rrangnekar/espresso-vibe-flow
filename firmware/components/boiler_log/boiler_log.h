#pragma once
#include "boiler_ring.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/core/component.h"

namespace esphome::boiler_log {

/// Holds the ring and serves it: GET /boiler.bin. Sent straight from memory, so it needs no free heap. A
/// sample written meanwhile can only change the oldest or newest second.
class BoilerLog : public AsyncWebHandler, public Component {
 public:
  explicit BoilerLog(web_server_base::WebServerBase *base) : base_(base) {}

  void setup() override {
    this->base_->init();
    this->base_->add_handler(this);
  }
  float get_setup_priority() const override { return setup_priority::WIFI - 1.0f; }

  void add(float temperature, float target, float power) { this->ring_.add(temperature, target, power); }
  bool ago(uint16_t seconds, float &temperature, float &power) const {
    return this->ring_.ago(seconds, temperature, power);
  }

  bool canHandle(AsyncWebServerRequest *request) const override {
    char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
    return request->method() == HTTP_GET && request->url_to(url_buf) == "/boiler.bin";
  }
  void handleRequest(AsyncWebServerRequest *request) override {
    request->send(request->beginResponse(200, "application/octet-stream",
                                         reinterpret_cast<const uint8_t *>(&this->ring_), sizeof(this->ring_)));
  }

 protected:
  web_server_base::WebServerBase *base_;
  BoilerRing ring_;
};

}  // namespace esphome::boiler_log
