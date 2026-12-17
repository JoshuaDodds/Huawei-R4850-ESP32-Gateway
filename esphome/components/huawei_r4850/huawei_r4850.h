// ESPHome glue for the Huawei R4850G2 gateway: CAN transport (ESP-IDF TWAI node API),
// ESPHome entities, the persisted release latch / trip / remembered offline settings and the
// REST API (/api/v1/...).
// Protocol and service logic live in protocol.h / controller.h (pure, host-tested).
#pragma once

#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif

#include <string>

#include "controller.h"
#include "protocol.h"
#include "twai_transport.h"

namespace esphome::huawei_r4850 {

using ::r4850::CanState;
using ::r4850::Controller;
using ::r4850::ControllerConfig;
namespace proto = ::r4850::proto;

class HuaweiR4850 final : public Component, public AsyncWebHandler {
 public:
  explicit HuaweiR4850(web_server_base::WebServerBase *base) : base_(base) {}

  void set_pins(int tx, int rx) { transport_.configure(tx, rx, 125000); }
  void set_always_listen_only(bool v) { always_listen_only_ = v; }
  void set_poll_interval(uint32_t ms) { cfg_.poll_interval_ms = ms; }
  void set_stale_timeout(uint32_t ms) { cfg_.stale_ms = ms; }
  void set_startup_holdoff(uint32_t ms) { cfg_.startup_holdoff_ms = ms; }
  void set_publish_interval(uint32_t ms) { publish_interval_ms_ = ms; }
  void set_firmware_version(const char *v) { firmware_version_ = v; }
  void set_allow_settings_writes(bool v) { allow_writes_ = v; }
  void set_allow_standby(bool v) { allow_standby_ = v; }
  void set_allow_emergency_test(bool v) { allow_emergency_test_ = v; }

#ifdef USE_SENSOR
  void set_field_sensor(uint8_t field, sensor::Sensor *s) {
    if (field < proto::FIELD_COUNT)
      field_sensors_[field] = s;
  }
  void set_frames_rx_sensor(sensor::Sensor *s) { frames_rx_sensor_ = s; }
#endif
#ifdef USE_TEXT_SENSOR
  void set_can_state_sensor(text_sensor::TextSensor *s) { can_state_sensor_ = s; }
  void set_control_state_sensor(text_sensor::TextSensor *s) { control_state_sensor_ = s; }
#endif
#ifdef USE_BINARY_SENSOR
  void set_telemetry_valid_sensor(binary_sensor::BinarySensor *s) { telemetry_valid_sensor_ = s; }
  void set_rectifier_seen_sensor(binary_sensor::BinarySensor *s) { rectifier_seen_sensor_ = s; }
#endif

  // Component
  void setup() override;
  void loop() override;
  void dump_config() override;
  // Right after the network stack exists (httpd needs it), never waiting for a Wi-Fi connection:
  // CAN must run without Wi-Fi.
  float get_setup_priority() const override { return setup_priority::WIFI - 1.0f; }

  // AsyncWebHandler: everything under /api/
  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *request) override;
  void handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) override;
  bool isRequestHandlerTrivial() const override { return false; }

  // Release latch (safe from any task). Persisted from the main loop.
  void request_release();
  bool request_rearm();          // false: over-voltage trip latched
  bool request_clear_trip();     // false: not released

 protected:
  struct Persist {
    uint32_t magic;
    uint8_t released;
    uint8_t ov_tripped;   // over-voltage trip latched
    uint8_t reserved[2];
    float ov_trip_value;  // measured output voltage at the trip
  };
  static constexpr uint32_t PERSIST_MAGIC = 0x48524C32;  // "HRL2"
  // Offline (non-volatile) settings the rectifier acknowledged: the rectifier cannot be asked
  // for them, so the gateway remembers the last acknowledged values.
  struct OfflinePersist {
    uint32_t magic;
    uint8_t voltage_known;
    uint8_t current_known;
    uint16_t voltage_raw;
    uint16_t current_raw;
    uint16_t reserved;
    float current_a;
  };
  static constexpr uint32_t OFFLINE_MAGIC = 0x48524F31;  // "HRO1"

  void publish_();
  void persist_latch_();
  void persist_offline_();
  std::string telemetry_json_(uint32_t now);
  std::string status_json_(uint32_t now);
  std::string settings_json_(uint32_t now);
  std::string info_json_();
  struct CmdOutcome {
    ::r4850::SubmitResult submit{::r4850::SubmitResult::BUSY};
    proto::EncodeError enc{proto::EncodeError::OK};
    ::r4850::Command cmd{};
  };
  CmdOutcome run_command_(proto::Setting s, double value);
  CmdOutcome run_standby_();
  CmdOutcome run_emergency_(bool shutdown);
  CmdOutcome wait_command_(CmdOutcome o, uint32_t seq);
  void handle_setting_(AsyncWebServerRequest *request, const std::string &body);

  web_server_base::WebServerBase *base_;
  TwaiTransport transport_;
  bool always_listen_only_{false};
  bool transport_failed_{false};
  uint32_t transport_retry_at_{0};
  ControllerConfig cfg_{};
  bool holdoff_was_active_{true};
  Controller *ctl_{nullptr};
  Mutex lock_;
  ESPPreferenceObject pref_;
  ESPPreferenceObject offline_pref_;
  bool offline_dirty_{false};
  bool allow_writes_{false};
  bool allow_standby_{false};  // EXPERIMENTAL: POST /api/v1/control/standby
  bool allow_emergency_test_{false};  // TEST ONLY: POST /api/v1/control/emergency-off|-clear
  bool latch_dirty_{false};
  bool latch_restored_{false};   // false: no valid stored latch, defaulted to released
  uint32_t publish_interval_ms_{1000};
  uint32_t last_publish_{0};
  uint32_t last_bus_check_{0};
  const char *firmware_version_{"unknown"};
  TwaiStats bus_status_{};
  void sync_transport_(uint32_t now);

  // request body (httpd serves one request at a time per handler)
  std::string body_;
  bool body_too_large_{false};

#ifdef USE_SENSOR
  sensor::Sensor *field_sensors_[proto::FIELD_COUNT]{};
  sensor::Sensor *frames_rx_sensor_{nullptr};
#endif
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *can_state_sensor_{nullptr};
  text_sensor::TextSensor *control_state_sensor_{nullptr};
#endif
#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *telemetry_valid_sensor_{nullptr};
  binary_sensor::BinarySensor *rectifier_seen_sensor_{nullptr};
#endif
};

}  // namespace esphome::huawei_r4850
