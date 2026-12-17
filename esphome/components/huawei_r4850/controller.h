// Rectifier service: polling, telemetry cache with per-field timestamps, release latch,
// over-voltage trip, serialized setting commands, model info and CAN diagnostics.
// Pure C++ (no ESPHome / ESP-IDF headers): driven by the ESPHome component on the device and by a
// fake transport in tests/.
//
// Not thread-safe: the owner serialises access (the ESPHome component holds a mutex).
// Time is a monotonic millisecond counter; all comparisons use wrap-safe uint32 arithmetic.
#pragma once

#include <cstdint>
#include <functional>

#include "protocol.h"

namespace r4850 {

enum class CanState : uint8_t {
  RELEASED,   // release latch set: the gateway transmits nothing
  HOLDOFF,    // start-up hold-off: listen-only until the rectifier has been heard long enough
  STARTING,   // polling, no complete telemetry yet
  ONLINE,     // polling, essential telemetry fresh
  STALE,      // polling, but essential telemetry older than stale_ms (or never after a while)
  BUS_OFF,    // controller reports bus-off
};
const char *can_state_str(CanState s);

struct ControllerConfig {
  uint32_t poll_interval_ms{1000};
  uint32_t stale_ms{3000};
  uint32_t ack_timeout_ms{1000};
  uint32_t command_gap_ms{300};    // minimum time between two setting commands
  // Start-up hold-off: nothing is sent (the node stays listen-only) until the rectifier has been
  // heard without a gap for this long, so it finishes its own start before the gateway talks
  // to it. 0 disables it. The ESPHome component sets it (default 20 s).
  uint32_t startup_holdoff_ms{0};
  uint32_t holdoff_gap_ms{2000};     // a longer silence restarts the hold-off timer
  uint32_t holdoff_rearm_ms{10000};  // no rectifier frame this long: hold-off applies again
  // Over-voltage protection (always on). The first output reading above OVERVOLTAGE_TRIP_V this
  // boot, while polling, writes 48.0 V online, then offline; the output must read
  // <= OV_CORRECT_VERIFY_V within ov_correct_window_ms of the detection. Anything else (a
  // refused or missing ACK, the output staying high, a second over-voltage, one seen during the
  // hold-off) sends power off (01 31 = 01).
  uint32_t ov_correct_window_ms{3000};
  uint32_t ov_poll_ms{250};             // poll interval while correcting
  uint32_t ov_off_fall_ms{5000};        // after the power-off ACK the output must fall this fast
};

// IDLE: nothing seen. CORRECTING: writing 48.0 V. CORRECTED: written and honoured.
// SHUTTING_DOWN: power off sent / being sent. SHUT_DOWN: power off acknowledged and the output
// fell. FAILED: power off not acknowledged (two sends) or the output did not fall: the gateway is
// silent for the rest of the boot.
enum class OvState : uint8_t { IDLE, CORRECTING, CORRECTED, SHUTTING_DOWN, SHUT_DOWN, FAILED };
const char *ov_state_str(OvState s);

struct FieldSample {
  bool seen{false};
  uint32_t raw{0};
  uint32_t at{0};
};

struct IdStat {
  uint32_t id{0};
  uint32_t count{0};
  uint32_t last_at{0};
  uint8_t data[8]{};
};

struct Counters {
  uint32_t polls_sent{0};
  uint32_t poll_failures{0};      // driver refused the frame (queue full, bus-off, listen-only, ...)
  uint32_t reads_sent{0};         // info / E-label / register-get requests
  uint32_t frames_rx{0};
  uint32_t telemetry_frames{0};
  uint32_t invalid_frames{0};     // standard ID, RTR, wrong DLC
  uint32_t unknown_ids{0};
  uint32_t unknown_fields{0};     // telemetry frames with an unknown register
  uint32_t acks_rx{0};
  uint32_t stray_acks{0};         // ACKs that match no outstanding command
  uint32_t commands_sent{0};
  uint32_t unsolicited_rx{0};
  uint32_t foreign_tx_ids{0};     // frames with our own TX IDs: another controller on the bus
  uint32_t overvoltage_corrections{0};
  uint32_t overvoltage_shutdowns{0};
};

// ---- model info (0x50 info + 0xD2 E-label) ----
struct ModelInfo {
  bool any{false};
  bool has_nominal{false};
  double nominal_a{0};
  bool has_serial{false};
  uint8_t serial[6]{};
  char barcode[13]{};        // info regs 3 + 4, ASCII
  bool has_versions{false};
  uint16_t hw_version{0}, dcdc_version{0}, pfc_version{0};
  bool has_slot{false};
  uint8_t slot_top{0}, slot_bottom{0};
  bool complete{false};      // last info register seen
};

static constexpr size_t ELABEL_MAX = 480;
struct ELabel {
  char text[ELABEL_MAX + 1]{};
  size_t len{0};
  bool complete{false};
  bool overflow{false};
};
// Value of "Key=" in the E-label text, without CR/LF. False if absent.
bool elabel_value(const ELabel &e, const char *key, char *out, size_t out_size);

// ---- register-get probe (does the rectifier answer a read of a setting register?) ----
struct Probe {
  uint8_t reg{0};
  bool pending{false};   // requested, not yet sent
  bool sent{false};
  bool answered{false};
  uint8_t status{0};
  uint8_t value[6]{};
};

// ---- settings ----
struct KnownSetting {
  bool known{false};
  uint16_t raw{0};
  double value{0};          // V or A
  uint32_t at{0};           // millis of the ACK (only meaningful when from_this_boot)
  bool from_this_boot{false};
};

enum class CmdState : uint8_t { IDLE, QUEUED, SENT, OK, REJECTED, TIMEOUT, NOT_SENT, MISMATCH };
const char *cmd_state_str(CmdState s);
inline bool cmd_finished(CmdState s) { return s != CmdState::QUEUED && s != CmdState::SENT; }

enum class CmdKind : uint8_t { SETTING, POWER };

struct Command {
  uint32_t seq{0};
  CmdKind kind{CmdKind::SETTING};
  proto::Setting setting{proto::Setting::ONLINE_VOLTAGE};  // only for SETTING
  double requested{0};
  uint16_t raw{0};
  CmdState state{CmdState::IDLE};
  uint32_t queued_at{0}, sent_at{0}, done_at{0};
  uint8_t ack_status{0};
  uint32_t ack_raw{0};
  bool late{false};          // success ACK arrived after the timeout
  bool cleared{false};       // an unresolved outcome was acknowledged by the user
  proto::Frame frame{};
};

enum class SubmitResult : uint8_t {
  ACCEPTED,
  RELEASED,          // silent: no CAN transmissions allowed (over-voltage protection failed)
  CAN_NOT_READY,     // bus-off or no valid telemetry (rectifier not answering)
  BUSY,              // a command is outstanding
  UNRESOLVED,        // the last command's outcome is unknown: clear it first
  RATE_LIMITED,      // command_gap_ms not elapsed
  INVALID_VALUE,     // encoder refused (see EncodeError)
  HOLDOFF,           // start-up hold-off: not talking to the rectifier yet
};
const char *submit_result_str(SubmitResult r);

class Controller {
 public:
  using SendFn = std::function<bool(const proto::Frame &)>;
  static constexpr size_t MAX_IDS = 16;
  static constexpr size_t PROBE_COUNT = 4;

  Controller(ControllerConfig cfg, SendFn send);

  // Silent mode. released=true stops every transmission immediately; false starts polling (it
  // never replays a setpoint). The owner starts polling at boot; only a failed over-voltage
  // shutdown makes the controller silent again. Refused (false) once that happened.
  bool set_released(bool released, uint32_t now);
  bool released() const { return released_; }

  // Start-up hold-off (see ControllerConfig). Independent of the release latch: it is tracked
  // while released too. While active, loop() sends nothing and the node must be listen-only.
  bool holdoff_active() const { return !holdoff_done_; }
  int64_t holdoff_heard_ms(uint32_t now) const;  // -1: rectifier not heard (or gap)

  // Over-voltage protection (see ControllerConfig).
  OvState ov_state() const { return ov_state_; }
  double ov_value() const { return ov_value_; }  // output voltage that started the current step
  uint32_t ov_at() const { return ov_at_; }
  // True once per change of the protection state (for the owner to log).
  bool take_ov_event() {
    const bool e = ov_event_;
    ov_event_ = false;
    return e;
  }

  void set_bus_off(bool bus_off) { bus_off_ = bus_off; }

  void on_frame(const proto::Frame &f, uint32_t now);
  // Sends at most one frame per call: a queued command, a due poll, or a pending read.
  void loop(uint32_t now);

  // ---- settings ----
  SubmitResult submit(proto::Setting s, double value, uint32_t now, uint32_t *seq_out = nullptr,
                      proto::EncodeError *enc_out = nullptr);
  const Command &command() const { return cmd_; }
  // One power command (01 31 = 01 off, 00 on), same gates and ACK handling as a setting.
  SubmitResult submit_power(bool off, uint32_t now, uint32_t *seq_out = nullptr);
  // Ends the start-up hold-off now (for power on while the output is off, when the rectifier
  // may report "not ready" and the hold-off would never end). Polling starts at once.
  bool end_holdoff(uint32_t now);
  bool unresolved() const {
    return !cmd_.cleared && (cmd_.state == CmdState::TIMEOUT || cmd_.state == CmdState::MISMATCH);
  }
  bool clear_unresolved();
  const KnownSetting &known(proto::Setting s) const { return known_[proto::setting_index(s)]; }
  // Restore an offline value remembered in the gateway's NVS (acknowledged earlier).
  void restore_known(proto::Setting s, uint16_t raw, double value);
  // True once after an offline setting was acknowledged (for the owner to persist).
  bool take_offline_event() {
    const bool e = offline_event_;
    offline_event_ = false;
    return e;
  }
  // Reported by the rectifier (info 00 01), for display only: current scaling is fixed (protocol.h).
  double nominal_a() const { return info_.has_nominal ? info_.nominal_a : 0.0; }

  // ---- state ----
  CanState state(uint32_t now) const;
  bool fresh(proto::Field f, uint32_t now) const;
  const FieldSample &sample(proto::Field f) const { return fields_[size_t(f)]; }
  bool telemetry_valid(uint32_t now) const;     // output voltage, output current, input voltage fresh
  int64_t telemetry_age_ms(uint32_t now) const;  // oldest essential sample, -1 if never
  bool rectifier_seen() const { return any_rx_; }
  int64_t last_rx_age_ms(uint32_t now) const { return any_rx_ ? int64_t(uint32_t(now - last_rx_at_)) : -1; }

  bool status_bits_seen() const { return status_bits_seen_; }
  uint64_t status_bits() const { return status_bits_; }
  bool ready_seen() const { return ready_seen_; }
  bool ready() const { return ready_; }
  uint16_t load_raw() const { return load_raw_; }

  // Output charge / energy since boot (or reset), integrated per telemetry set with real elapsed time.
  double output_ah() const { return ah_; }
  double output_wh() const { return wh_; }
  void reset_energy() { ah_ = wh_ = 0; }

  const ModelInfo &info() const { return info_; }
  const ELabel &elabel() const { return elabel_; }
  const Probe *probes() const { return probes_; }
  // Only on explicit request (diagnostics): one 0x82 register-get per setting register.
  void request_probe();

  const Counters &counters() const { return counters_; }
  const IdStat *ids() const { return ids_; }
  size_t id_count() const { return id_count_; }
  const ControllerConfig &config() const { return cfg_; }

 private:
  void note_id_(const proto::Frame &f, uint32_t now);
  void on_ack_(const proto::Frame &f, uint32_t now);
  void integrate_(uint32_t now);
  bool send_(const proto::Frame &f, uint32_t now);
  void stop_talking_(uint32_t now);
  SubmitResult gate_(uint32_t now) const;  // ACCEPTED if a command may be queued now
  bool update_holdoff_(uint32_t now);  // true on the pass the hold-off ends

  ControllerConfig cfg_;
  SendFn send_fn_;
  bool released_{true};   // fail closed until the owner of this object restores the latch
  bool holdoff_done_{false};
  bool heard_{false};
  uint32_t heard_since_{0};
  uint32_t heard_last_{0};
  // over-voltage protection
  void on_output_voltage_(double v, uint32_t now);
  void start_correction_(double v, uint32_t now);
  void start_shutdown_(double v, uint32_t now);
  void fail_(uint32_t now);
  void step_ov_(uint32_t now);  // queues the next correction write or power off, or fails
  void step_correction_(uint32_t now);
  void step_shutdown_(uint32_t now);
  void queue_(const proto::Frame &f, CmdKind kind, proto::Setting s, uint16_t raw, uint32_t now);
  enum class CorrStep : uint8_t { ONLINE_PENDING, ONLINE_SENT, OFFLINE_PENDING, OFFLINE_SENT, VERIFY };
  OvState ov_state_{OvState::IDLE};
  CorrStep corr_step_{CorrStep::ONLINE_PENDING};
  bool corr_low_{false};        // a reading <= OV_CORRECT_VERIFY_V since the online ACK
  uint32_t off_seq_{0};         // the power-off command being waited for
  uint8_t off_sends_{0};
  uint32_t off_acked_at_{0};
  bool off_fell_{false};         // the output fell after the power-off ACK
  bool ov_event_{false};
  bool silenced_{false};        // a failed shutdown: silent until reboot
  double ov_value_{0.0};
  uint32_t ov_at_{0};
  bool bus_off_{false};
  bool poll_started_{false};
  uint32_t last_poll_at_{0};
  uint32_t polling_since_{0};
  uint32_t last_tx_at_{0};
  bool any_rx_{false};
  uint32_t last_rx_at_{0};
  FieldSample fields_[proto::FIELD_COUNT]{};
  Counters counters_{};
  IdStat ids_[MAX_IDS]{};
  size_t id_count_{0};

  bool status_bits_seen_{false};
  uint64_t status_bits_{0};
  bool ready_seen_{false};
  bool ready_{false};
  uint16_t load_raw_{0};

  double ah_{0}, wh_{0};
  bool integ_started_{false};
  uint32_t integ_at_{0};

  // background reads
  ModelInfo info_{};
  ELabel elabel_{};
  Probe probes_[PROBE_COUNT]{};
  uint32_t info_req_at_{0};
  bool info_req_sent_{false};
  uint32_t elabel_req_at_{0};
  bool elabel_req_sent_{false};

  // settings
  Command cmd_{};
  uint32_t next_seq_{1};
  KnownSetting known_[proto::SETTING_COUNT]{};
  bool offline_event_{false};
};

}  // namespace r4850
