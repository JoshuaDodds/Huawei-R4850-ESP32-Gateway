#include "huawei_r4850.h"

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/core/version.h"

#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "json_body.h"

#include <cinttypes>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace esphome::huawei_r4850 {

static const char *const TAG = "huawei_r4850";
static constexpr size_t MAX_BODY = 256;
static constexpr uint32_t BUS_CHECK_INTERVAL_MS = 250;

using proto::Field;
using proto::Setting;
using ::r4850::CmdState;
using ::r4850::FlatJson;
using ::r4850::SubmitResult;

// ---------------------------------------------------------------- small JSON writer
namespace {
class Json {
 public:
  Json() { s_.reserve(1024); }
  Json &raw(const char *t) {
    s_.append(t);
    return *this;
  }
  Json &key(const char *k) {
    comma_();
    s_.push_back('"');
    s_.append(k);
    s_.append("\":");
    first_ = true;  // the value follows without a comma
    pending_value_ = true;
    return *this;
  }
  Json &str(const char *v) {
    value_prefix_();
    s_.push_back('"');
    for (const char *p = v; *p; p++) {
      const char c = *p;
      if (c == '"' || c == '\\') {
        s_.push_back('\\');
        s_.push_back(c);
      } else if (uint8_t(c) < 0x20) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "\\u%04x", unsigned(uint8_t(c)));
        s_.append(buf);
      } else {
        s_.push_back(c);
      }
    }
    s_.push_back('"');
    return *this;
  }
  Json &num(double v, int decimals = 3) {
    value_prefix_();
    if (!std::isfinite(v)) {
      s_.append("null");
    } else {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
      s_.append(buf);
    }
    return *this;
  }
  Json &integer(int64_t v) {
    value_prefix_();
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%" PRId64, v);
    s_.append(buf);
    return *this;
  }
  // -1 -> null (used for "unknown" ages)
  Json &age(int64_t v) {
    if (v < 0)
      return null();
    return integer(v);
  }
  Json &boolean(bool v) {
    value_prefix_();
    s_.append(v ? "true" : "false");
    return *this;
  }
  Json &null() {
    value_prefix_();
    s_.append("null");
    return *this;
  }
  Json &obj() {
    value_prefix_();
    s_.push_back('{');
    first_ = true;
    return *this;
  }
  Json &end_obj() {
    s_.push_back('}');
    first_ = false;
    return *this;
  }
  Json &arr() {
    value_prefix_();
    s_.push_back('[');
    first_ = true;
    return *this;
  }
  Json &end_arr() {
    s_.push_back(']');
    first_ = false;
    return *this;
  }
  std::string take() { return std::move(s_); }

 private:
  void comma_() {
    if (!first_)
      s_.push_back(',');
    first_ = false;
  }
  void value_prefix_() {
    if (pending_value_) {
      pending_value_ = false;
      first_ = false;
      return;
    }
    comma_();  // array element
  }
  std::string s_;
  bool first_{true};
  bool pending_value_{false};
};

void send_json(AsyncWebServerRequest *request, int code, const std::string &body) {
  httpd_req_t *r = *request;
  const char *status;
  switch (code) {
    case 200: status = "200 OK"; break;
    case 400: status = "400 Bad Request"; break;
    case 403: status = "403 Forbidden"; break;
    case 404: status = "404 Not Found"; break;
    case 405: status = "405 Method Not Allowed"; break;
    case 409: status = "409 Conflict"; break;
    case 413: status = "413 Payload Too Large"; break;
    case 422: status = "422 Unprocessable Entity"; break;
    case 429: status = "429 Too Many Requests"; break;
    case 502: status = "502 Bad Gateway"; break;
    case 503: status = "503 Service Unavailable"; break;
    case 504: status = "504 Gateway Timeout"; break;
    default: status = "500 Internal Server Error"; break;
  }
  httpd_resp_set_status(r, status);
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  httpd_resp_send(r, body.data(), ssize_t(body.size()));
}

void send_error(AsyncWebServerRequest *request, int code, const char *error, const char *message) {
  Json j;
  j.obj().key("error").str(error).key("message").str(message).end_obj();
  send_json(request, code, j.take());
}

// Exact body {"confirm":true}, whitespace outside strings ignored.
bool is_confirm_body(const std::string &body) {
  std::string compact;
  bool in_str = false;
  for (char c : body) {
    if (c == '"')
      in_str = !in_str;
    if (!in_str && (c == ' ' || c == '\t' || c == '\r' || c == '\n'))
      continue;
    compact.push_back(c);
  }
  return compact == "{\"confirm\":true}";
}

void hex8(const uint8_t *d, char *out) {  // "01 75 00 00 00 00 D5 C8"
  static const char *const HEX = "0123456789ABCDEF";
  for (int i = 0; i < 8; i++) {
    out[i * 3] = HEX[d[i] >> 4];
    out[i * 3 + 1] = HEX[d[i] & 0xF];
    out[i * 3 + 2] = (i == 7) ? '\0' : ' ';
  }
}
}  // namespace

// ---------------------------------------------------------------- component
void HuaweiR4850::setup() {
  ctl_ = new Controller(cfg_, [this](const proto::Frame &f) {
    // Called from Controller::loop(), i.e. the main loop with lock_ held.
    return this->transport_.send(f);
  });

  // Release latch: restore it; with nothing valid stored, stay released (no TX until rearmed).
  pref_ = global_preferences->make_preference<Persist>(fnv1_hash("huawei_r4850_latch_v1"), true);
  Persist p{};
  bool released = true, tripped = false;
  float trip_v = 0.0f;
  if (pref_.load(&p) && p.magic == PERSIST_MAGIC && p.released <= 1 && p.ov_tripped <= 1) {
    released = p.released != 0;
    tripped = p.ov_tripped != 0;
    trip_v = p.ov_trip_value;
    latch_restored_ = true;
  }
  {
    LockGuard g(lock_);
    ctl_->restore_overvoltage_trip(tripped, trip_v);
    ctl_->set_released(released || tripped, millis());
  }
  ESP_LOGI(TAG, "Release latch %s: %s", latch_restored_ ? "restored" : "not stored (first boot)",
           (released || tripped) ? "RELEASED (listen-only, no CAN transmissions)" : "polling (read-only)");
  if (tripped)
    ESP_LOGE(TAG, "OVER-VOLTAGE TRIP latched (%.2f V measured): polling blocked until cleared", trip_v);

  // Offline settings acknowledged earlier (the rectifier has no readback for them).
  offline_pref_ = global_preferences->make_preference<OfflinePersist>(fnv1_hash("huawei_r4850_offline_v1"), true);
  OfflinePersist o{};
  if (offline_pref_.load(&o) && o.magic == OFFLINE_MAGIC) {
    LockGuard g(lock_);
    if (o.voltage_known == 1 && o.voltage_raw <= proto::HARD_MAX_VOLTAGE_RAW)
      ctl_->restore_known(Setting::OFFLINE_VOLTAGE, o.voltage_raw, double(o.voltage_raw) / 1024.0);
    if (o.current_known == 1 && o.current_raw <= proto::CURRENT_RAW_MAX && std::isfinite(o.current_a))
      ctl_->restore_known(Setting::OFFLINE_CURRENT, o.current_raw, double(o.current_a));
  }

  sync_transport_(millis());

  base_->init();
  base_->add_handler(this);
}

// The TWAI node follows the release latch and the start-up hold-off: listen-only (no TX, no ACK)
// while released or holding off, normal mode only while polling. A build with can_listen_only stays listen-only always.
void HuaweiR4850::sync_transport_(uint32_t now) {
  bool quiet;
  {
    LockGuard g(lock_);
    quiet = ctl_->released() || ctl_->holdoff_active();
  }
  const TwaiMode want = (quiet || always_listen_only_) ? TwaiMode::LISTEN_ONLY : TwaiMode::NORMAL;
  if (transport_.mode() == want && !transport_failed_)
    return;
  if (transport_failed_ && int32_t(now - transport_retry_at_) < 0)
    return;
  transport_failed_ = !transport_.set_mode(want);
  if (transport_failed_)
    transport_retry_at_ = now + 5000;  // bounded retry of the driver setup
}

void HuaweiR4850::loop() {
  const uint32_t now = millis();
  sync_transport_(now);  // apply a release/rearm before anything is sent
  transport_.loop(now);
  {
    LockGuard g(lock_);
    proto::Frame f;
    for (int i = 0; i < 96 && transport_.receive(&f); i++)
      ctl_->on_frame(f, now);
    if (now - last_bus_check_ >= BUS_CHECK_INTERVAL_MS) {
      last_bus_check_ = now;
      bus_status_ = transport_.stats();
      ctl_->set_bus_off(bus_status_.bus_off);
    }
    ctl_->loop(now);
    if (ctl_->take_trip_event()) {
      latch_dirty_ = true;
      ESP_LOGE(TAG, "OVER-VOLTAGE TRIP: output %.2f V > %.1f V. Released: all CAN transmissions stopped",
               ctl_->overvoltage_trip_value(), proto::OVERVOLTAGE_TRIP_V);
    }
    if (ctl_->take_offline_event())
      offline_dirty_ = true;
    const bool holding = ctl_->holdoff_active();
    if (holding != holdoff_was_active_) {
      holdoff_was_active_ = holding;
      if (holding)
        ESP_LOGW(TAG, "Rectifier silent: start-up hold-off again, listen-only until it is heard");
      else
        ESP_LOGI(TAG, "Start-up hold-off over: rectifier heard for %" PRIu32 " ms", cfg_.startup_holdoff_ms);
    }
  }
  sync_transport_(now);  // a trip switches the node to listen-only right away
  if (latch_dirty_)
    persist_latch_();
  if (offline_dirty_)
    persist_offline_();
  if (now - last_publish_ >= publish_interval_ms_) {
    last_publish_ = now;
    publish_();
  }
}

void HuaweiR4850::persist_latch_() {
  Persist p{};
  {
    LockGuard g(lock_);
    p.magic = PERSIST_MAGIC;
    p.released = ctl_->released() ? 1 : 0;
    p.ov_tripped = ctl_->overvoltage_tripped() ? 1 : 0;
    p.ov_trip_value = float(ctl_->overvoltage_trip_value());
    latch_dirty_ = false;
  }
  const bool released = p.released != 0;
  // Saved only on a change (release/rearm), so flash wear is negligible; sync now so the latch
  // survives a reboot right after the request.
  if (pref_.save(&p) && global_preferences->sync()) {
    ESP_LOGI(TAG, "Release latch stored: %s", released ? "released" : "polling");
  } else {
    ESP_LOGE(TAG, "Failed to store the release latch");
  }
}

void HuaweiR4850::persist_offline_() {
  OfflinePersist o{};
  {
    LockGuard g(lock_);
    const auto &v = ctl_->known(Setting::OFFLINE_VOLTAGE);
    const auto &c = ctl_->known(Setting::OFFLINE_CURRENT);
    o.magic = OFFLINE_MAGIC;
    o.voltage_known = v.known ? 1 : 0;
    o.voltage_raw = v.raw;
    o.current_known = c.known ? 1 : 0;
    o.current_raw = c.raw;
    o.current_a = float(c.value);
    offline_dirty_ = false;
  }
  if (offline_pref_.save(&o) && global_preferences->sync())
    ESP_LOGI(TAG, "Acknowledged offline settings remembered");
  else
    ESP_LOGE(TAG, "Failed to store the offline settings");
}

void HuaweiR4850::request_release() {
  LockGuard g(lock_);
  ctl_->set_released(true, millis());
  latch_dirty_ = true;
}

bool HuaweiR4850::request_rearm() {
  LockGuard g(lock_);
  if (!ctl_->set_released(false, millis()))
    return false;
  latch_dirty_ = true;
  return true;
}

bool HuaweiR4850::request_clear_trip() {
  LockGuard g(lock_);
  if (!ctl_->clear_overvoltage_trip())
    return false;
  latch_dirty_ = true;
  return true;
}

void HuaweiR4850::publish_() {
  const uint32_t now = millis();
  float values[proto::FIELD_COUNT];
  bool valid, seen, released;
  uint32_t frames;
  CanState state;
  {
    LockGuard g(lock_);
    for (size_t i = 0; i < proto::FIELD_COUNT; i++) {
      const Field f = Field(i);
      values[i] = (!ctl_->released() && ctl_->fresh(f, now))
                      ? float(proto::field_value(f, ctl_->sample(f).raw))
                      : NAN;  // stale or released: unknown, never a fabricated zero
    }
    valid = ctl_->telemetry_valid(now);
    seen = ctl_->rectifier_seen();
    released = ctl_->released();
    frames = ctl_->counters().frames_rx;
    state = ctl_->state(now);
  }
#ifdef USE_SENSOR
  for (size_t i = 0; i < proto::FIELD_COUNT; i++) {
    auto *s = field_sensors_[i];
    if (s == nullptr)
      continue;
    const bool both_nan = std::isnan(values[i]) && std::isnan(s->state);
    if (!both_nan && values[i] != s->state)
      s->publish_state(values[i]);
  }
  if (frames_rx_sensor_ != nullptr && frames_rx_sensor_->state != float(frames))
    frames_rx_sensor_->publish_state(float(frames));
#endif
#ifdef USE_TEXT_SENSOR
  if (can_state_sensor_ != nullptr) {
    const char *st = ::r4850::can_state_str(state);
    if (can_state_sensor_->state != st)
      can_state_sensor_->publish_state(st);
  }
  if (control_state_sensor_ != nullptr) {
    const char *cs = released ? "released" : "polling";
    if (control_state_sensor_->state != cs)
      control_state_sensor_->publish_state(cs);
  }
#endif
#ifdef USE_BINARY_SENSOR
  if (telemetry_valid_sensor_ != nullptr)
    telemetry_valid_sensor_->publish_state(valid);
  if (rectifier_seen_sensor_ != nullptr)
    rectifier_seen_sensor_->publish_state(seen);
#endif
  (void) valid;
  (void) seen;
  (void) released;
  (void) frames;
  (void) state;
}

void HuaweiR4850::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Huawei R4850G2 gateway v%s\n"
                "  Poll interval: %" PRIu32 " ms\n"
                "  Stale after: %" PRIu32 " ms\n"
                "  Start-up hold-off: rectifier heard for %" PRIu32 " ms before any TX\n"
                "  Settings writes: %s\n"
                "  Standby (01 32): %s, emergency test (01 31): %s\n"
                "  Voltage hard max: %.1f V, over-voltage trip: %.1f V\n"
                "  Release latch: %s%s",
                firmware_version_, cfg_.poll_interval_ms, cfg_.stale_ms, cfg_.startup_holdoff_ms, allow_writes_ ? "enabled" : "disabled",
                allow_standby_ ? "enabled" : "disabled", allow_emergency_test_ ? "enabled" : "disabled",
                proto::HARD_MAX_VOLTAGE_V,
                proto::OVERVOLTAGE_TRIP_V,
                (ctl_ != nullptr && ctl_->released()) ? "released" : "polling",
                latch_restored_ ? "" : " (default, nothing stored)");
}

// ---------------------------------------------------------------- JSON documents
std::string HuaweiR4850::telemetry_json_(uint32_t now) {
  LockGuard g(lock_);
  Json j;
  const bool released = ctl_->released();
  j.obj();
  j.key("schema_version").integer(1);
  j.key("valid").boolean(ctl_->telemetry_valid(now));
  j.key("state").str(::r4850::can_state_str(ctl_->state(now)));
  j.key("age_ms").age(released ? -1 : ctl_->telemetry_age_ms(now));
  for (size_t i = 0; i < proto::FIELD_COUNT; i++) {
    const Field f = Field(i);
    const auto &info = proto::field_info(f);
    const bool ok = !released && ctl_->fresh(f, now);
    if (f == Field::MAX_OUTPUT_CURRENT) {
      // The current limit in effect (raw / 20, see protocol.h).
      j.key("max_output_current_a");
      if (ok)
        j.num(proto::current_limit_a(ctl_->sample(f).raw), 2);
      else
        j.null();
    }
    j.key(info.key);
    if (!ok) {
      j.null();
    } else if (f == Field::MAX_OUTPUT_CURRENT || f == Field::OPERATING_HOURS) {
      j.integer(int64_t(ctl_->sample(f).raw));
    } else {
      j.num(proto::field_value(f, ctl_->sample(f).raw), 3);
    }
  }
  j.key("nominal_current_a");
  if (ctl_->nominal_a() > 0)
    j.num(ctl_->nominal_a(), 1);
  else
    j.null();
  j.key("output_ah").num(ctl_->output_ah(), 4);
  j.key("output_wh").num(ctl_->output_wh(), 2);
  j.key("ready");
  if (!released && ctl_->ready_seen())
    j.boolean(ctl_->ready());
  else
    j.null();
  j.key("status_bits");
  if (!released && ctl_->status_bits_seen()) {
    char b[16];
    std::snprintf(b, sizeof(b), "%012" PRIX64, ctl_->status_bits());
    j.str(b);
  } else {
    j.null();
  }
  j.end_obj();
  return j.take();
}

std::string HuaweiR4850::status_json_(uint32_t now) {
  Json j;
  j.obj();
  j.key("schema_version").integer(1);
  j.key("firmware").obj();
  j.key("name").str("huawei-r4850-gateway");
  j.key("version").str(firmware_version_);
  j.key("esphome").str(ESPHOME_VERSION);
  j.end_obj();
  j.key("uptime_s").integer(int64_t(millis_64() / 1000ULL));

#ifdef USE_WIFI
  if (wifi::global_wifi_component != nullptr) {
    j.key("wifi").obj();
    j.key("connected").boolean(wifi::global_wifi_component->is_connected());
    char ssid[wifi::SSID_BUFFER_SIZE];
    j.key("ssid").str(wifi::global_wifi_component->wifi_ssid_to(ssid));
    j.key("rssi_dbm").integer(wifi::global_wifi_component->wifi_rssi());
    char ip[network::IP_ADDRESS_BUFFER_SIZE];
    auto addrs = wifi::global_wifi_component->get_ip_addresses();
    j.key("ip").str(addrs[0].str_to(ip));
    j.end_obj();
  }
#endif

  LockGuard g(lock_);
  const auto &c = ctl_->counters();
  const bool released = ctl_->released();
  j.key("control").obj();
  j.key("state").str(released ? "released" : "polling");
  j.key("release_latched").boolean(released);
  j.key("latch_source").str(latch_restored_ ? "stored" : "default");
  j.key("overvoltage_trip").boolean(ctl_->overvoltage_tripped());
  j.key("overvoltage_trip_v");
  if (ctl_->overvoltage_tripped())
    j.num(ctl_->overvoltage_trip_value(), 2);
  else
    j.null();
  j.key("voltage_hard_max_v").num(proto::HARD_MAX_VOLTAGE_V, 1);
  j.key("overvoltage_trip_threshold_v").num(proto::OVERVOLTAGE_TRIP_V, 1);
  j.key("settings_writes").str(allow_writes_ ? "enabled" : "disabled");
  j.key("standby").str(allow_standby_ ? "enabled" : "disabled");  // EXPERIMENTAL
  j.key("emergency_test").str(allow_emergency_test_ ? "enabled" : "disabled");  // TEST ONLY
  j.key("policy").str("hold");  // client/Wi-Fi loss: keep polling, no writes (no lease yet)
  j.end_obj();

  j.key("can").obj();
  j.key("state").str(::r4850::can_state_str(ctl_->state(now)));
  j.key("bitrate").integer(125000);
  j.key("controller").str(twai_mode_str(transport_.mode()));
  j.key("controller_failed").boolean(transport_failed_);
  j.key("error_state").str(bus_status_.error_state);
  j.key("bus_off").boolean(bus_status_.bus_off);
  j.key("tx_error_counter").integer(bus_status_.tec);
  j.key("rx_error_counter").integer(bus_status_.rec);
  j.key("bus_errors").integer(bus_status_.bus_errors);
  j.key("tx_failed").integer(bus_status_.tx_failed);
  j.key("rx_dropped").integer(bus_status_.rx_dropped);
  j.key("bus_off_recoveries").integer(bus_status_.recoveries);
  j.key("rectifier_seen").boolean(ctl_->rectifier_seen());
  j.key("last_rx_age_ms").age(ctl_->last_rx_age_ms(now));
  j.key("telemetry_valid").boolean(ctl_->telemetry_valid(now));
  j.key("poll_interval_ms").integer(ctl_->config().poll_interval_ms);
  j.key("stale_ms").integer(ctl_->config().stale_ms);
  j.key("startup_holdoff").obj();
  j.key("active").boolean(ctl_->holdoff_active());
  j.key("heard_ms").age(ctl_->holdoff_heard_ms(now));
  j.key("required_ms").integer(ctl_->config().startup_holdoff_ms);
  j.end_obj();
  j.key("counters").obj();
  j.key("polls_sent").integer(c.polls_sent);
  j.key("poll_failures").integer(c.poll_failures);
  j.key("frames_rx").integer(c.frames_rx);
  j.key("telemetry_frames").integer(c.telemetry_frames);
  j.key("unsolicited_rx").integer(c.unsolicited_rx);
  j.key("acks_rx").integer(c.acks_rx);
  j.key("stray_acks").integer(c.stray_acks);
  j.key("commands_sent").integer(c.commands_sent);
  j.key("reads_sent").integer(c.reads_sent);
  j.key("invalid_frames").integer(c.invalid_frames);
  j.key("unknown_ids").integer(c.unknown_ids);
  j.key("unknown_fields").integer(c.unknown_fields);
  j.key("foreign_tx_ids").integer(c.foreign_tx_ids);
  j.key("overvoltage_trips").integer(c.overvoltage_trips);
  j.end_obj();
  j.key("load_raw");
  if (ctl_->ready_seen())
    j.integer(ctl_->load_raw());
  else
    j.null();
  j.key("ids").arr();
  for (size_t i = 0; i < ctl_->id_count(); i++) {
    const auto &s = ctl_->ids()[i];
    char id[12], data[24];
    std::snprintf(id, sizeof(id), "0x%08" PRIX32, s.id);
    hex8(s.data, data);
    j.obj();
    j.key("id").str(id);
    j.key("count").integer(s.count);
    j.key("age_ms").integer(int64_t(uint32_t(now - s.last_at)));
    j.key("data").str(data);
    j.end_obj();
  }
  j.end_arr();
  j.end_obj();
  j.end_obj();
  return j.take();
}

namespace {
void setting_obj(Json &j, const char *key, const ::r4850::KnownSetting &k, uint32_t now, int decimals) {
  j.key(key).obj();
  j.key("value");
  if (k.known)
    j.num(k.value, decimals);
  else
    j.null();
  j.key("raw");
  if (k.known)
    j.integer(k.raw);
  else
    j.null();
  // acknowledged: the rectifier acknowledged it during this boot; remembered: acknowledged
  // earlier, kept in the gateway's flash; null: not set through this gateway
  j.key("source");
  if (!k.known)
    j.null();
  else
    j.str(k.from_this_boot ? "acknowledged" : "remembered");
  j.key("age_s");
  if (k.known && k.from_this_boot)
    j.integer(int64_t(uint32_t(now - k.at) / 1000));
  else
    j.null();
  j.end_obj();
}

void command_obj(Json &j, const ::r4850::Command &c, uint32_t now, bool unresolved) {
  j.obj();
  if (c.seq == 0) {
    j.key("state").str("idle");
    j.end_obj();
    return;
  }
  j.key("seq").integer(c.seq);
  j.key("setting").str(c.kind == ::r4850::CmdKind::STANDBY     ? "standby"
                       : c.kind == ::r4850::CmdKind::EMERGENCY ? (c.raw ? "emergency_off" : "emergency_clear")
                                                               : proto::setting_key(c.setting));
  j.key("requested").num(c.requested, 3);
  j.key("raw").integer(c.raw);
  j.key("state").str(::r4850::cmd_state_str(c.state));
  j.key("unresolved").boolean(unresolved);
  j.key("late_ack").boolean(c.late);
  j.key("age_s").integer(int64_t(uint32_t(now - c.queued_at) / 1000));
  j.end_obj();
}
}  // namespace

std::string HuaweiR4850::settings_json_(uint32_t now) {
  LockGuard g(lock_);
  Json j;
  const double nominal = ctl_->nominal_a();
  const bool released = ctl_->released();
  j.obj();
  j.key("schema_version").integer(1);
  j.key("writes_enabled").boolean(allow_writes_);
  j.key("writable").boolean(allow_writes_ && !released && !ctl_->overvoltage_tripped() &&
                            ctl_->telemetry_valid(now) && !ctl_->unresolved());
  j.key("current_raw_per_a").num(proto::CURRENT_RAW_PER_A, 1);
  j.key("nominal_current_a");
  if (nominal > 0)
    j.num(nominal, 1);
  else
    j.null();
  j.key("limits").obj();
  j.key("hard_max_voltage_v").num(proto::HARD_MAX_VOLTAGE_V, 2);
  j.key("overvoltage_trip_v").num(proto::OVERVOLTAGE_TRIP_V, 2);
  j.key("online_voltage_min_v").num(proto::ONLINE_VOLTAGE_MIN_V, 2);
  j.key("offline_voltage_min_v").num(proto::OFFLINE_VOLTAGE_MIN_V, 2);
  j.key("current_max_a").num(double(proto::CURRENT_RAW_MAX) / proto::CURRENT_RAW_PER_A, 2);
  j.end_obj();

  j.key("online").obj();
  setting_obj(j, "voltage_v", ctl_->known(Setting::ONLINE_VOLTAGE), now, 2);
  setting_obj(j, "current_a", ctl_->known(Setting::ONLINE_CURRENT), now, 2);
  j.end_obj();

  // Read from the rectifier: 0x76 is the current limit it applies now. Online values start from
  // the offline ones and this gateway always writes both, so it reads back the setting (or less,
  // if the rectifier derates).
  j.key("in_effect").obj();
  const bool lim_ok = !released && ctl_->fresh(Field::MAX_OUTPUT_CURRENT, now);
  const uint32_t lim_raw = ctl_->sample(Field::MAX_OUTPUT_CURRENT).raw;
  j.key("current_limit_raw");
  if (lim_ok)
    j.integer(lim_raw);
  else
    j.null();
  j.key("current_limit_a");
  if (lim_ok)
    j.num(proto::current_limit_a(lim_raw), 2);
  else
    j.null();
  const auto &oc = ctl_->known(Setting::OFFLINE_CURRENT);
  j.key("current_matches_setting");
  if (lim_ok && oc.known)
    j.boolean(lim_raw == oc.raw);
  else
    j.null();
  j.key("output_voltage_v");
  if (!released && ctl_->fresh(Field::OUTPUT_VOLTAGE, now))
    j.num(proto::field_value(Field::OUTPUT_VOLTAGE, ctl_->sample(Field::OUTPUT_VOLTAGE).raw), 2);
  else
    j.null();
  j.end_obj();

  j.key("offline").obj();
  setting_obj(j, "voltage_v", ctl_->known(Setting::OFFLINE_VOLTAGE), now, 2);
  setting_obj(j, "current_a", ctl_->known(Setting::OFFLINE_CURRENT), now, 2);
  j.end_obj();

  j.key("command");
  command_obj(j, ctl_->command(), now, ctl_->unresolved());
  j.end_obj();
  return j.take();
}

std::string HuaweiR4850::info_json_() {
  LockGuard g(lock_);
  const auto &in = ctl_->info();
  const auto &el = ctl_->elabel();
  Json j;
  j.obj();
  j.key("schema_version").integer(1);
  j.key("info_complete").boolean(in.complete);
  j.key("nominal_current_a");
  if (in.has_nominal)
    j.num(in.nominal_a, 1);
  else
    j.null();
  j.key("serial");
  if (in.has_serial) {
    char b[16];
    std::snprintf(b, sizeof(b), "%02X%02X%02X%02X%02X%02X", in.serial[0], in.serial[1], in.serial[2],
                  in.serial[3], in.serial[4], in.serial[5]);
    j.str(b);
  } else {
    j.null();
  }
  j.key("barcode");
  if (in.barcode[0] != '\0')
    j.str(in.barcode);
  else
    j.null();
  j.key("versions");
  if (in.has_versions) {
    j.obj();
    j.key("hardware").integer(in.hw_version);
    j.key("dcdc_software").integer(in.dcdc_version);
    j.key("pfc_software").integer(in.pfc_version);
    j.end_obj();
  } else {
    j.null();
  }
  j.key("elabel_complete").boolean(el.complete);
  static const char *const KEYS[][2] = {{"BoardType", "board_type"}, {"BarCode", "bar_code"},
                                        {"Item", "item"},           {"Description", "description"},
                                        {"Manufactured", "manufactured"}, {"VendorName", "vendor"},
                                        {"Model", "model"}};
  j.key("elabel").obj();
  for (const auto &k : KEYS) {
    char v[96];
    j.key(k[1]);
    if (el.complete && ::r4850::elabel_value(el, k[0], v, sizeof(v)))
      j.str(v);
    else
      j.null();
  }
  j.end_obj();
  j.key("elabel_text");
  if (el.complete)
    j.str(el.text);
  else
    j.null();
  j.key("register_get_probe").arr();
  for (size_t i = 0; i < Controller::PROBE_COUNT; i++) {
    const auto &p = ctl_->probes()[i];
    char reg[8], val[20];
    std::snprintf(reg, sizeof(reg), "01 %02X", p.reg);
    j.obj();
    j.key("register").str(reg);
    j.key("sent").boolean(p.sent);
    j.key("answered").boolean(p.answered);
    if (p.answered) {
      std::snprintf(val, sizeof(val), "%02X %02X %02X %02X %02X %02X", p.value[0], p.value[1], p.value[2],
                    p.value[3], p.value[4], p.value[5]);
      j.key("status").integer(p.status);
      j.key("value").str(val);
    }
    j.end_obj();
  }
  j.end_arr();
  j.end_obj();
  return j.take();
}

// Runs one setting command: submit, then block this httpd task (never the main loop) until the
// rectifier answers or the ACK times out. A timeout is an unknown outcome: never retried.
HuaweiR4850::CmdOutcome HuaweiR4850::run_command_(Setting s, double value) {
  CmdOutcome o;
  uint32_t seq = 0;
  for (int attempt = 0;; attempt++) {
    {
      LockGuard g(lock_);
      o.submit = ctl_->submit(s, value, millis(), &seq, &o.enc);
    }
    if (o.submit != SubmitResult::RATE_LIMITED || attempt >= 10)
      break;
    vTaskDelay(pdMS_TO_TICKS(100));  // the gap between two commands of one request
  }
  if (o.submit != SubmitResult::ACCEPTED)
    return o;
  ESP_LOGW(TAG, "Setting %s = %.3f requested (cmd %" PRIu32 ")", proto::setting_key(s), value, seq);
  o = wait_command_(o, seq);
  if (o.cmd.state == CmdState::OK)
    ESP_LOGW(TAG, "Setting %s acknowledged (raw %u)", proto::setting_key(s), unsigned(o.cmd.raw));
  else
    ESP_LOGE(TAG, "Setting %s: %s", proto::setting_key(s), ::r4850::cmd_state_str(o.cmd.state));
  return o;
}

HuaweiR4850::CmdOutcome HuaweiR4850::run_standby_() {
  CmdOutcome o;
  uint32_t seq = 0;
  {
    LockGuard g(lock_);
    o.submit = ctl_->submit_standby(millis(), &seq);
  }
  if (o.submit != SubmitResult::ACCEPTED)
    return o;
  ESP_LOGW(TAG, "STANDBY requested (cmd %" PRIu32 "): the output and this gateway will switch off", seq);
  o = wait_command_(o, seq);
  if (o.cmd.state == CmdState::OK)
    ESP_LOGW(TAG, "Standby acknowledged");
  else
    ESP_LOGE(TAG, "Standby: %s", ::r4850::cmd_state_str(o.cmd.state));
  return o;
}

// TEST ONLY: 01 31 = 01 (shutdown) or 00 (default). For 00 the start-up hold-off is ended first:
// while the output is off the rectifier may report "not ready", and the hold-off would never end.
// Then it waits up to 6 s for polling to give live telemetry (nothing is sent before that).
HuaweiR4850::CmdOutcome HuaweiR4850::run_emergency_(bool shutdown) {
  CmdOutcome o;
  uint32_t seq = 0;
  const uint32_t start = millis();
  for (;;) {
    {
      LockGuard g(lock_);
      if (!shutdown && !ctl_->released() && ctl_->end_holdoff(millis()))
        ESP_LOGW(TAG, "Start-up hold-off ended by request (01 31 = 00 test): polling now");
      o.submit = ctl_->submit_emergency(shutdown, millis(), &seq);
    }
    const bool waitable = o.submit == SubmitResult::RATE_LIMITED ||
                          (!shutdown && o.submit == SubmitResult::CAN_NOT_READY);
    if (!waitable || millis() - start > 6000)
      break;
    vTaskDelay(pdMS_TO_TICKS(200));
  }
  if (o.submit != SubmitResult::ACCEPTED)
    return o;
  ESP_LOGW(TAG, "EMERGENCY %s requested (01 31 = %02X, cmd %" PRIu32 ")", shutdown ? "SHUTDOWN" : "CLEAR",
           shutdown ? 1u : 0u, seq);
  o = wait_command_(o, seq);
  if (o.cmd.seq == seq)
    ESP_LOGW(TAG, "Emergency %s: %s (ACK byte0 %02X)", shutdown ? "shutdown" : "clear",
             ::r4850::cmd_state_str(o.cmd.state), o.cmd.ack_status);
  return o;
}

// Blocks this httpd task (never the main loop) until the command finished or the ACK deadline.
HuaweiR4850::CmdOutcome HuaweiR4850::wait_command_(CmdOutcome o, uint32_t seq) {
  const uint32_t deadline = millis() + cfg_.ack_timeout_ms + 1000;
  while (true) {
    vTaskDelay(pdMS_TO_TICKS(20));
    {
      LockGuard g(lock_);
      o.cmd = ctl_->command();
    }
    if (o.cmd.seq != seq || ::r4850::cmd_finished(o.cmd.state) || int32_t(millis() - deadline) > 0)
      break;
  }
  return o;
}

namespace {
// HTTP code and message for a command that was accepted and ran.
int outcome_code(CmdState st, const char **msg) {
  switch (st) {
    case CmdState::OK: *msg = "acknowledged"; return 200;
    case CmdState::REJECTED: *msg = "the rectifier refused the value: nothing changed"; return 422;
    case CmdState::NOT_SENT: *msg = "the frame could not be sent: nothing changed"; return 503;
    case CmdState::MISMATCH: *msg = "the rectifier acknowledged a different value: outcome unknown"; return 502;
    default: *msg = "no acknowledgement: outcome unknown, check the rectifier"; return 504;
  }
}
}  // namespace

// POST /api/v1/settings {"voltage_v": 48.0, "confirm": true} or {"current_a": x, "confirm": true}.
// Writes the offline (non-volatile) value, then the same online value, so the two never differ
// and the rectifier's reported current limit (0x76) reads back both.
void HuaweiR4850::handle_setting_(AsyncWebServerRequest *request, const std::string &body) {
  if (!allow_writes_)
    return send_error(request, 403, "writes_disabled", "settings writes are disabled in this build (allow_settings_writes)");
  FlatJson b;
  static const char *const ALLOWED[] = {"voltage_v", "current_a", "confirm", nullptr};
  if (!b.parse(body) || !b.only(ALLOWED))
    return send_error(request, 400, "bad_body", "send {\"current_a\":20,\"confirm\":true} or {\"voltage_v\":48.0,\"confirm\":true}");
  const bool has_v = b.has("voltage_v"), has_c = b.has("current_a");
  if (has_v == has_c)
    return send_error(request, 400, "one_setting", "send exactly one of voltage_v or current_a");
  double value;
  if (!b.number(has_v ? "voltage_v" : "current_a", &value))
    return send_error(request, 400, "bad_value", "the value must be a number");
  if (!b.is_true("confirm"))
    return send_error(request, 400, "confirm_required",
                      "settings are stored in the rectifier's memory: add \"confirm\":true");
  const Setting off = has_v ? Setting::OFFLINE_VOLTAGE : Setting::OFFLINE_CURRENT;
  const Setting on = has_v ? Setting::ONLINE_VOLTAGE : Setting::ONLINE_CURRENT;

  // Both values must be encodable before anything is sent (the online range is wider, but check).
  {
    proto::Frame f;
    for (Setting s : {off, on}) {
      const proto::EncodeError e = proto::encode_setting(s, value, &f);
      if (e != proto::EncodeError::OK) {
        Json j;
        j.obj().key("error").str("invalid_value").key("reason").str(proto::encode_error_str(e));
        j.key("message").str(e == proto::EncodeError::ABOVE_HARD_VOLTAGE_LIMIT ? "above the 48.0 V hard limit: refused"
                                                                                : "value out of range");
        j.end_obj();
        return send_json(request, 422, j.take());
      }
    }
  }

  Json j;
  j.obj();
  j.key("setting").str(has_v ? "voltage_v" : "current_a");
  j.key("requested").num(value, 3);
  int code = 200;
  const char *msg = "offline and online settings acknowledged";
  for (Setting s : {off, on}) {
    const CmdOutcome o = run_command_(s, value);
    j.key(proto::is_offline(s) ? "offline" : "online").obj();
    if (o.submit != SubmitResult::ACCEPTED) {
      j.key("result").str(::r4850::submit_result_str(o.submit));
      j.end_obj();
      code = (o.submit == SubmitResult::CAN_NOT_READY || o.submit == SubmitResult::HOLDOFF) ? 503
             : o.submit == SubmitResult::INVALID_VALUE                                     ? 422
                                                                                           : 409;
      msg = o.submit == SubmitResult::UNRESOLVED
                ? "the last command's outcome is unknown: check, then POST /api/v1/settings/clear-unresolved"
            : o.submit == SubmitResult::HOLDOFF
                ? "start-up hold-off: the gateway is not talking to the rectifier yet"
                : "not possible now (released, tripped, busy or no telemetry)";
      break;
    }
    j.key("result").str(::r4850::cmd_state_str(o.cmd.state));
    j.key("raw").integer(o.cmd.raw);
    j.end_obj();
    code = outcome_code(o.cmd.state, &msg);
    if (code != 200) {
      if (!proto::is_offline(s) && o.cmd.state != CmdState::OK)
        msg = o.cmd.state == CmdState::REJECTED || o.cmd.state == CmdState::NOT_SENT
                  ? "offline stored; the online value was not applied (applies at the next online entry)"
                  : "offline stored; online outcome unknown";
      break;
    }
  }
  j.key("message").str(msg);
  j.end_obj();
  send_json(request, code, j.take());
}

// ---------------------------------------------------------------- REST API
bool HuaweiR4850::canHandle(AsyncWebServerRequest *request) const {
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(url_buf);
  return url.size() >= 5 && std::strncmp(url.c_str(), "/api/", 5) == 0;
}

void HuaweiR4850::handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index,
                             size_t total) {
  if (index == 0) {
    body_.clear();
    body_too_large_ = total > MAX_BODY;
  }
  if (!body_too_large_)
    body_.append(reinterpret_cast<const char *>(data), len);
}

void HuaweiR4850::handleRequest(AsyncWebServerRequest *request) {
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
  const std::string url = request->url_to(url_buf).str();
  const bool get = request->method() == HTTP_GET;
  const bool post = request->method() == HTTP_POST;
  const uint32_t now = millis();
  std::string body;
  body.swap(body_);  // consume (empty for GET and form posts)
  const bool too_large = body_too_large_;
  body_too_large_ = false;
  if (post) {
    const auto host = request->get_header("Host");
    if (host.has_value() && !::r4850::host_allowed(host.value()))
      return send_error(request, 403, "host_not_allowed",
                        "POST needs the gateway's IP address or .local name in the Host header");
  }

  if (url == "/api/v1/telemetry") {
    if (!get)
      return send_error(request, 405, "method_not_allowed", "use GET");
    return send_json(request, 200, telemetry_json_(now));
  }
  if (url == "/api/v1/status") {
    if (!get)
      return send_error(request, 405, "method_not_allowed", "use GET");
    return send_json(request, 200, status_json_(now));
  }
  if (url == "/api/v1/control/release") {
    if (!post)
      return send_error(request, 405, "method_not_allowed", "use POST");
    // Always available, needs no body: stops every CAN transmission and latches.
    request_release();
    ESP_LOGW(TAG, "Released via API: all CAN transmissions stopped");
    Json j;
    j.obj().key("accepted").boolean(true).key("control").str("released").end_obj();
    return send_json(request, 200, j.take());
  }
  if (url == "/api/v1/control/rearm") {
    if (!post)
      return send_error(request, 405, "method_not_allowed", "use POST");
    if (too_large)
      return send_error(request, 413, "body_too_large", "body over 256 bytes");
    if (!is_confirm_body(body))
      return send_error(request, 400, "confirm_required",
                        "send {\"confirm\":true}: polling makes the rectifier enter online mode");
    if (!request_rearm())
      return send_error(request, 409, "overvoltage_trip_latched",
                        "an over-voltage trip is latched: find the cause, then POST /api/v1/control/clear-trip");
    ESP_LOGW(TAG, "Rearmed via API: read-only polling started (no setpoints sent)");
    Json j;
    j.obj().key("accepted").boolean(true).key("control").str("polling").end_obj();
    return send_json(request, 200, j.take());
  }
  if (url == "/api/v1/control/standby") {
    // EXPERIMENTAL: switches the rectifier output off (01 32 = 01). The gateway runs from that
    // output and switches off with it; a mains power cycle brings both back.
    if (!post)
      return send_error(request, 405, "method_not_allowed", "use POST");
    if (!allow_standby_)
      return send_error(request, 403, "standby_disabled", "standby is disabled in this build (allow_standby)");
    if (too_large)
      return send_error(request, 413, "body_too_large", "body over 256 bytes");
    if (!is_confirm_body(body))
      return send_error(request, 400, "confirm_required",
                        "send {\"confirm\":true}: the output switches off until a mains power cycle");
    const CmdOutcome o = run_standby_();
    Json j;
    j.obj().key("command").str("standby");
    int code;
    const char *msg;
    if (o.submit != SubmitResult::ACCEPTED) {
      j.key("result").str(::r4850::submit_result_str(o.submit));
      code = (o.submit == SubmitResult::CAN_NOT_READY || o.submit == SubmitResult::HOLDOFF) ? 503 : 409;
      msg = "not possible now: nothing sent";
    } else {
      j.key("result").str(::r4850::cmd_state_str(o.cmd.state));
      code = outcome_code(o.cmd.state, &msg);
      if (code == 200)
        msg = "standby acknowledged: the output switches off, and this gateway with it";
    }
    j.key("message").str(msg).end_obj();
    return send_json(request, code, j.take());
  }
  if (url == "/api/v1/control/emergency-off" || url == "/api/v1/control/emergency-clear") {
    // TEST ONLY: 01 31 (emergency shutdown control): -off sends 01, -clear sends 00 (default).
    const bool shutdown = url == "/api/v1/control/emergency-off";
    if (!post)
      return send_error(request, 405, "method_not_allowed", "use POST");
    if (!allow_emergency_test_)
      return send_error(request, 403, "emergency_test_disabled",
                        "the emergency shutdown test is disabled in this build (allow_emergency_test)");
    if (too_large)
      return send_error(request, 413, "body_too_large", "body over 256 bytes");
    if (!is_confirm_body(body))
      return send_error(request, 400, "confirm_required", "send {\"confirm\":true}");
    const CmdOutcome o = run_emergency_(shutdown);
    Json j;
    j.obj().key("command").str(shutdown ? "emergency_off" : "emergency_clear");
    int code;
    const char *msg;
    if (o.submit != SubmitResult::ACCEPTED) {
      j.key("result").str(::r4850::submit_result_str(o.submit));
      code = (o.submit == SubmitResult::CAN_NOT_READY || o.submit == SubmitResult::HOLDOFF) ? 503 : 409;
      msg = "not possible now: nothing sent";
    } else {
      j.key("result").str(::r4850::cmd_state_str(o.cmd.state));
      if (o.cmd.state == CmdState::OK || o.cmd.state == CmdState::REJECTED || o.cmd.state == CmdState::MISMATCH) {
        char b[4];
        std::snprintf(b, sizeof(b), "%02X", o.cmd.ack_status);
        j.key("ack_byte0").str(b);
      }
      code = outcome_code(o.cmd.state, &msg);
      if (code == 200)
        msg = shutdown ? "emergency shutdown acknowledged" : "01 31 = 00 acknowledged";
      else if (code == 422)
        msg = "the rectifier refused it: nothing changed";
    }
    j.key("message").str(msg).end_obj();
    return send_json(request, code, j.take());
  }
  if (url == "/api/v1/control/clear-trip") {
    if (!post)
      return send_error(request, 405, "method_not_allowed", "use POST");
    if (too_large)
      return send_error(request, 413, "body_too_large", "body over 256 bytes");
    if (!is_confirm_body(body))
      return send_error(request, 400, "confirm_required", "send {\"confirm\":true}");
    if (!request_clear_trip())
      return send_error(request, 409, "not_released", "the trip can only be cleared while released");
    ESP_LOGW(TAG, "Over-voltage trip cleared via API (still released)");
    Json j;
    j.obj().key("accepted").boolean(true).key("control").str("released").end_obj();
    return send_json(request, 200, j.take());
  }
  if (url == "/api/v1/settings") {
    if (get)
      return send_json(request, 200, settings_json_(now));
    if (!post)
      return send_error(request, 405, "method_not_allowed", "use GET or POST");
    if (too_large)
      return send_error(request, 413, "body_too_large", "body over 256 bytes");
    return handle_setting_(request, body);
  }
  if (url == "/api/v1/settings/clear-unresolved") {
    if (!post)
      return send_error(request, 405, "method_not_allowed", "use POST");
    if (too_large || !is_confirm_body(body))
      return send_error(request, 400, "confirm_required", "send {\"confirm\":true}");
    bool ok;
    {
      LockGuard g(lock_);
      ok = ctl_->clear_unresolved();
    }
    if (!ok)
      return send_error(request, 409, "nothing_unresolved", "no command with an unknown outcome");
    ESP_LOGW(TAG, "Unresolved setting command cleared via API");
    Json j;
    j.obj().key("accepted").boolean(true).end_obj();
    return send_json(request, 200, j.take());
  }
  if (url == "/api/v1/info") {
    if (!get)
      return send_error(request, 405, "method_not_allowed", "use GET");
    return send_json(request, 200, info_json_());
  }
  if (url == "/api/v1/diag/probe-settings") {
    if (!post)
      return send_error(request, 405, "method_not_allowed", "use POST");
    if (too_large || !is_confirm_body(body))
      return send_error(request, 400, "confirm_required", "send {\"confirm\":true}");
    {
      LockGuard g(lock_);
      if (ctl_->released())
        return send_error(request, 409, "released", "start polling first");
      ctl_->request_probe();
    }
    ESP_LOGW(TAG, "Register-get probe of 01 00/01/03/04 requested");
    Json j;
    j.obj().key("accepted").boolean(true).key("result").str("GET /api/v1/info in a few seconds").end_obj();
    return send_json(request, 200, j.take());
  }
  if (url == "/api/v1/energy/reset") {
    if (!post)
      return send_error(request, 405, "method_not_allowed", "use POST");
    {
      LockGuard g(lock_);
      ctl_->reset_energy();
    }
    Json j;
    j.obj().key("accepted").boolean(true).end_obj();
    return send_json(request, 200, j.take());
  }
  return send_error(request, 404, "not_found", "unknown API path");
}

}  // namespace esphome::huawei_r4850
