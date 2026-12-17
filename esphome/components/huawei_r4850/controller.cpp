#include "controller.h"

#include <cstring>

namespace r4850 {

using proto::Field;
using proto::FrameKind;
using proto::Setting;

static constexpr uint32_t TX_SPACING_MS = 30;        // between two frames this gateway sends
static constexpr uint32_t QUEUE_GIVE_UP_MS = 250;    // a command the driver keeps refusing is NOT_SENT
static constexpr uint32_t INFO_RETRY_MS = 30000;
static constexpr uint32_t ELABEL_RETRY_MS = 60000;
static constexpr uint32_t INTEGRATE_MAX_GAP_MS = 5000;

const char *can_state_str(CanState s) {
  switch (s) {
    case CanState::RELEASED: return "silent";  // only a failed over-voltage shutdown
    case CanState::HOLDOFF: return "holdoff";
    case CanState::STARTING: return "starting";
    case CanState::ONLINE: return "online";
    case CanState::STALE: return "stale";
    case CanState::BUS_OFF: return "bus_off";
  }
  return "unknown";
}

const char *ov_state_str(OvState s) {
  switch (s) {
    case OvState::IDLE: return "idle";
    case OvState::CORRECTING: return "correcting";
    case OvState::CORRECTED: return "corrected";
    case OvState::SHUTTING_DOWN: return "shutting_down";
    case OvState::SHUT_DOWN: return "shut_down";
    case OvState::FAILED: return "failed";
  }
  return "?";
}

const char *cmd_state_str(CmdState s) {
  switch (s) {
    case CmdState::IDLE: return "idle";
    case CmdState::QUEUED: return "queued";
    case CmdState::SENT: return "sent";
    case CmdState::OK: return "ok";
    case CmdState::REJECTED: return "rejected";
    case CmdState::TIMEOUT: return "timeout";
    case CmdState::NOT_SENT: return "not_sent";
    case CmdState::MISMATCH: return "mismatch";
  }
  return "unknown";
}

const char *submit_result_str(SubmitResult r) {
  switch (r) {
    case SubmitResult::ACCEPTED: return "accepted";
    case SubmitResult::RELEASED: return "silent";
    case SubmitResult::CAN_NOT_READY: return "can_not_ready";
    case SubmitResult::BUSY: return "busy";
    case SubmitResult::UNRESOLVED: return "unresolved_command";
    case SubmitResult::RATE_LIMITED: return "rate_limited";
    case SubmitResult::INVALID_VALUE: return "invalid_value";
    case SubmitResult::HOLDOFF: return "startup_holdoff";
  }
  return "error";
}

static constexpr Field ESSENTIAL[] = {Field::OUTPUT_VOLTAGE, Field::OUTPUT_CURRENT, Field::INPUT_VOLTAGE};
static constexpr uint8_t PROBE_REGS[Controller::PROBE_COUNT] = {0x00, 0x01, 0x03, 0x04};

bool elabel_value(const ELabel &e, const char *key, char *out, size_t out_size) {
  if (out_size == 0)
    return false;
  const size_t klen = std::strlen(key);
  const char *p = e.text;
  const char *end = e.text + e.len;
  while (p < end) {
    const char *eol = p;
    while (eol < end && *eol != '\r' && *eol != '\n')
      eol++;
    if (size_t(eol - p) > klen && std::strncmp(p, key, klen) == 0 && p[klen] == '=') {
      size_t n = size_t(eol - (p + klen + 1));
      if (n >= out_size)
        n = out_size - 1;
      std::memcpy(out, p + klen + 1, n);
      out[n] = '\0';
      return true;
    }
    p = eol;
    while (p < end && (*p == '\r' || *p == '\n'))
      p++;
  }
  return false;
}

Controller::Controller(ControllerConfig cfg, SendFn send) : cfg_(cfg), send_fn_(std::move(send)) {
  holdoff_done_ = cfg_.startup_holdoff_ms == 0;
  for (size_t i = 0; i < PROBE_COUNT; i++)
    probes_[i].reg = PROBE_REGS[i];
}

// ---------------------------------------------------------------- silent mode
bool Controller::set_released(bool released, uint32_t now) {
  if (!released && silenced_)
    return false;  // a failed over-voltage shutdown: silent until reboot
  if (released == released_)
    return true;
  released_ = released;
  if (released) {
    stop_talking_(now);
  } else {
    poll_started_ = false;  // poll on the next loop() pass
    polling_since_ = now;
  }
  return true;
}

// Stops the conversation with the rectifier: a queued command is never sent, and the online
// values set from here are forgotten (without CAN traffic the rectifier returns to its offline
// values after ~60 s; after a power loss it starts fresh).
void Controller::stop_talking_(uint32_t now) {
  if (cmd_.state == CmdState::QUEUED) {
    cmd_.state = CmdState::NOT_SENT;
    cmd_.done_at = now;
  }
  known_[proto::setting_index(Setting::ONLINE_VOLTAGE)].known = false;
  known_[proto::setting_index(Setting::ONLINE_CURRENT)].known = false;
}

// ---------------------------------------------------------------- start-up hold-off
bool Controller::update_holdoff_(uint32_t now) {
  if (cfg_.startup_holdoff_ms == 0) {
    holdoff_done_ = true;
    return false;
  }
  if (holdoff_done_) {
    if (any_rx_ && uint32_t(now - last_rx_at_) <= cfg_.holdoff_rearm_ms)
      return false;
    // The rectifier went silent (powered down, or the bus is gone): treat its return as a
    // fresh start and hold off again.
    holdoff_done_ = false;
    heard_ = false;
    stop_talking_(now);
    if (ov_state_ == OvState::CORRECTING || ov_state_ == OvState::SHUTTING_DOWN)
      fail_(now);  // the rectifier stopped answering: nothing more can be done
  }
  if (heard_ && uint32_t(now - heard_last_) > cfg_.holdoff_gap_ms)
    heard_ = false;
  if (!heard_ || uint32_t(now - heard_since_) < cfg_.startup_holdoff_ms)
    return false;
  holdoff_done_ = true;
  poll_started_ = false;  // poll on the next pass, once the node is in normal mode
  polling_since_ = now;
  return true;
}

int64_t Controller::holdoff_heard_ms(uint32_t now) const {
  if (!heard_ || uint32_t(now - heard_last_) > cfg_.holdoff_gap_ms)
    return -1;
  return int64_t(uint32_t(now - heard_since_));
}

// ---------------------------------------------------------------- over-voltage protection
void Controller::on_output_voltage_(double v, uint32_t now) {
  const bool over = v > proto::OVERVOLTAGE_TRIP_V;
  switch (ov_state_) {
    case OvState::CORRECTING:
      if (v <= proto::OV_CORRECT_VERIFY_V && corr_step_ != CorrStep::ONLINE_PENDING &&
          corr_step_ != CorrStep::ONLINE_SENT) {
        corr_low_ = true;
        if (corr_step_ == CorrStep::VERIFY) {
          ov_state_ = OvState::CORRECTED;  // 48.0 V written online and offline, and honoured
          ov_event_ = true;
        }
      }
      return;
    case OvState::SHUTTING_DOWN:
    case OvState::FAILED:
      return;
    case OvState::SHUT_DOWN:
      if (v <= proto::OV_CORRECT_VERIFY_V)
        off_fell_ = true;  // the output fell: watch for a new over-voltage
      else if (over && off_fell_)
        start_shutdown_(v, now);  // switched back on, and over again
      return;
    case OvState::IDLE:
      if (over) {
        if (!released_ && holdoff_done_ && !bus_off_)
          start_correction_(v, now);
        else
          start_shutdown_(v, now);  // seen during the hold-off: another controller is polling
      }
      return;
    case OvState::CORRECTED:
      if (over)
        start_shutdown_(v, now);  // a second over-voltage this boot
      return;
  }
}

void Controller::queue_(const proto::Frame &f, CmdKind kind, Setting s, uint16_t raw, uint32_t now) {
  cmd_ = Command{};
  cmd_.seq = next_seq_++;
  cmd_.kind = kind;
  cmd_.setting = s;
  cmd_.requested = kind == CmdKind::POWER ? raw : proto::setting_value(s, raw);
  cmd_.raw = raw;
  cmd_.state = CmdState::QUEUED;
  cmd_.queued_at = now;
  cmd_.frame = f;
}

void Controller::start_correction_(double v, uint32_t now) {
  ov_state_ = OvState::CORRECTING;
  corr_step_ = CorrStep::ONLINE_PENDING;
  corr_low_ = false;
  ov_value_ = v;
  ov_at_ = now;
  ov_event_ = true;
  counters_.overvoltage_corrections++;
  if (cmd_.state == CmdState::QUEUED) {  // a queued request is dropped (never sent)
    cmd_.state = CmdState::NOT_SENT;
    cmd_.done_at = now;
  }
}

void Controller::start_shutdown_(double v, uint32_t now) {
  if (released_) {  // already silent: cannot send anything
    fail_(now);
    return;
  }
  ov_state_ = OvState::SHUTTING_DOWN;
  ov_value_ = v;
  ov_at_ = now;
  ov_event_ = true;
  off_seq_ = 0;
  off_sends_ = 0;
  counters_.overvoltage_shutdowns++;
  if (cmd_.state == CmdState::QUEUED) {
    cmd_.state = CmdState::NOT_SENT;
    cmd_.done_at = now;
  }
  end_holdoff(now);  // the node must be in normal mode to send it
}

// The shutdown could not be sent, acknowledged or honoured: stop every transmission. With no CAN
// traffic the rectifier falls back to its stored offline values (~60 s).
void Controller::fail_(uint32_t now) {
  ov_state_ = OvState::FAILED;
  ov_event_ = true;
  set_released(true, now);
  silenced_ = true;
}

void Controller::step_ov_(uint32_t now) {
  if (ov_state_ == OvState::CORRECTING)
    step_correction_(now);  // may switch to SHUTTING_DOWN: then power off goes out in this pass
  if (ov_state_ == OvState::SHUTTING_DOWN)
    step_shutdown_(now);
  if (ov_state_ == OvState::SHUT_DOWN && !off_fell_ && uint32_t(now - off_acked_at_) > cfg_.ov_off_fall_ms)
    fail_(now);  // acknowledged, but the output did not fall
}

void Controller::step_shutdown_(uint32_t now) {
  if (off_seq_ != 0 && cmd_.seq == off_seq_) {
    if (!cmd_finished(cmd_.state))
      return;
    if (cmd_.state == CmdState::OK) {
      ov_state_ = OvState::SHUT_DOWN;
      ov_event_ = true;
      off_acked_at_ = now;
      off_fell_ = false;
      return;
    }
    if (off_sends_ >= 2) {
      fail_(now);
      return;
    }
  } else if (!cmd_finished(cmd_.state)) {
    return;  // a command already on the bus: wait for its ACK or timeout (<= ack_timeout_ms)
  }
  // Power off can only lower the output, so a missing ACK gets one resend.
  queue_(proto::make_power_request(true), CmdKind::POWER, Setting::ONLINE_VOLTAGE, 1, now);
  off_seq_ = cmd_.seq;
  off_sends_++;
}

void Controller::step_correction_(uint32_t now) {
  if (uint32_t(now - ov_at_) > cfg_.ov_correct_window_ms) {
    start_shutdown_(ov_value_, now);  // not honoured in time
    return;
  }
  if (!cmd_finished(cmd_.state))
    return;  // a command (ours, or one already on the bus) is still waiting for its ACK
  if (corr_step_ == CorrStep::ONLINE_SENT || corr_step_ == CorrStep::OFFLINE_SENT) {
    if (cmd_.state != CmdState::OK) {
      start_shutdown_(ov_value_, now);  // refused, unknown or not sent: no retries
      return;
    }
    if (corr_step_ == CorrStep::ONLINE_SENT) {
      corr_step_ = CorrStep::OFFLINE_PENDING;
    } else {
      corr_step_ = CorrStep::VERIFY;
      if (corr_low_) {
        ov_state_ = OvState::CORRECTED;
        ov_event_ = true;
        return;
      }
    }
  }
  if (corr_step_ == CorrStep::VERIFY)
    return;  // on_output_voltage_() finishes it on a reading <= OV_CORRECT_VERIFY_V
  // Online first (takes effect at once), then offline (persists). 48.0 V only, via the encoder.
  const Setting st = corr_step_ == CorrStep::ONLINE_PENDING ? Setting::ONLINE_VOLTAGE : Setting::OFFLINE_VOLTAGE;
  proto::Frame f;
  uint16_t raw = 0;
  if (proto::encode_setting(st, proto::HARD_MAX_VOLTAGE_V, &f, &raw) != proto::EncodeError::OK) {
    start_shutdown_(ov_value_, now);
    return;
  }
  queue_(f, CmdKind::SETTING, st, raw, now);
  corr_step_ = corr_step_ == CorrStep::ONLINE_PENDING ? CorrStep::ONLINE_SENT : CorrStep::OFFLINE_SENT;
}

// ---------------------------------------------------------------- TX scheduling
bool Controller::send_(const proto::Frame &f, uint32_t now) {
  last_tx_at_ = now;
  return send_fn_ && send_fn_(f);
}

void Controller::loop(uint32_t now) {
  if (cmd_.state == CmdState::SENT && uint32_t(now - cmd_.sent_at) > cfg_.ack_timeout_ms) {
    cmd_.state = CmdState::TIMEOUT;  // outcome unknown: never retried
    cmd_.done_at = now;
  }
  if (update_holdoff_(now))
    return;  // give the owner one pass to switch the node to normal mode
  if (released_ || !holdoff_done_)
    return;  // no transmissions of any kind while released or holding off
  step_ov_(now);
  if (released_)
    return;  // the over-voltage shutdown failed: silent
  if (poll_started_ && uint32_t(now - last_tx_at_) < TX_SPACING_MS)
    return;

  // 1. a queued setting command
  if (cmd_.state == CmdState::QUEUED) {
    if (send_(cmd_.frame, now)) {
      cmd_.state = CmdState::SENT;
      cmd_.sent_at = now;
      counters_.commands_sent++;
    } else if (uint32_t(now - cmd_.queued_at) > QUEUE_GIVE_UP_MS) {
      cmd_.state = CmdState::NOT_SENT;  // definitely not on the bus
      cmd_.done_at = now;
    }
    return;
  }

  // 2. telemetry poll
  const uint32_t poll_ms = ov_state_ == OvState::CORRECTING ? cfg_.ov_poll_ms : cfg_.poll_interval_ms;
  if (!poll_started_ || uint32_t(now - last_poll_at_) >= poll_ms) {
    poll_started_ = true;
    last_poll_at_ = now;
    if (send_(proto::make_poll(), now))
      counters_.polls_sent++;
    else
      counters_.poll_failures++;
    return;
  }

  // 3. one-off reads, only while the rectifier answers
  if (!telemetry_valid(now))
    return;
  if (!info_.complete && (!info_req_sent_ || uint32_t(now - info_req_at_) > INFO_RETRY_MS)) {
    info_req_sent_ = true;
    info_req_at_ = now;
    if (send_(proto::make_info_request(), now))
      counters_.reads_sent++;
    return;
  }
  if (info_.complete && !elabel_.complete && (!elabel_req_sent_ || uint32_t(now - elabel_req_at_) > ELABEL_RETRY_MS)) {
    elabel_req_sent_ = true;
    elabel_req_at_ = now;
    if (send_(proto::make_elabel_request(), now))
      counters_.reads_sent++;
    return;
  }
  for (auto &p : probes_) {
    if (p.pending) {
      p.pending = false;
      p.sent = true;
      if (send_(proto::make_get_request(p.reg), now))
        counters_.reads_sent++;
      return;
    }
  }
}

// ---------------------------------------------------------------- settings
SubmitResult Controller::gate_(uint32_t now) const {
  if (released_)
    return SubmitResult::RELEASED;
  if (!holdoff_done_)
    return SubmitResult::HOLDOFF;
  if (bus_off_ || !telemetry_valid(now))
    return SubmitResult::CAN_NOT_READY;
  if (!cmd_finished(cmd_.state) || ov_state_ == OvState::CORRECTING || ov_state_ == OvState::SHUTTING_DOWN)
    return SubmitResult::BUSY;
  if (unresolved())
    return SubmitResult::UNRESOLVED;
  if (cmd_.seq != 0 && uint32_t(now - cmd_.done_at) < cfg_.command_gap_ms)
    return SubmitResult::RATE_LIMITED;
  return SubmitResult::ACCEPTED;
}

SubmitResult Controller::submit_power(bool off, uint32_t now, uint32_t *seq_out) {
  const SubmitResult g = gate_(now);
  if (g != SubmitResult::ACCEPTED)
    return g;
  cmd_ = Command{};
  cmd_.seq = next_seq_++;
  cmd_.kind = CmdKind::POWER;
  cmd_.requested = off ? 1 : 0;
  cmd_.raw = off ? 1 : 0;
  cmd_.state = CmdState::QUEUED;
  cmd_.queued_at = now;
  cmd_.frame = proto::make_power_request(off);
  if (seq_out != nullptr)
    *seq_out = cmd_.seq;
  return SubmitResult::ACCEPTED;
}

bool Controller::end_holdoff(uint32_t now) {
  if (holdoff_done_)
    return false;
  holdoff_done_ = true;
  poll_started_ = false;
  polling_since_ = now;
  return true;
}

SubmitResult Controller::submit(Setting s, double value, uint32_t now, uint32_t *seq_out,
                                proto::EncodeError *enc_out) {
  const SubmitResult g = gate_(now);
  if (g != SubmitResult::ACCEPTED)
    return g;
  proto::Frame f;
  uint16_t raw = 0;
  const proto::EncodeError e = proto::encode_setting(s, value, &f, &raw);
  if (enc_out != nullptr)
    *enc_out = e;
  if (e != proto::EncodeError::OK)
    return SubmitResult::INVALID_VALUE;
  cmd_ = Command{};
  cmd_.seq = next_seq_++;
  cmd_.setting = s;
  cmd_.requested = value;
  cmd_.raw = raw;
  cmd_.state = CmdState::QUEUED;
  cmd_.queued_at = now;
  cmd_.frame = f;
  if (seq_out != nullptr)
    *seq_out = cmd_.seq;
  return SubmitResult::ACCEPTED;
}

bool Controller::clear_unresolved() {
  if (!unresolved())
    return false;
  cmd_.cleared = true;
  return true;
}

void Controller::request_probe() {
  for (auto &p : probes_) {
    const uint8_t reg = p.reg;
    p = Probe{};
    p.reg = reg;
    p.pending = true;
  }
}

void Controller::restore_known(Setting s, uint16_t raw, double value) {
  auto &k = known_[proto::setting_index(s)];
  k.known = true;
  k.raw = raw;
  k.value = value;
  k.at = 0;
  k.from_this_boot = false;
}

void Controller::on_ack_(const proto::Frame &f, uint32_t now) {
  counters_.acks_rx++;
  proto::Ack a;
  if (!proto::decode_ack(f, &a))
    return;
  const bool waiting = cmd_.state == CmdState::SENT || (cmd_.state == CmdState::TIMEOUT && !cmd_.cleared);
  const bool control = cmd_.kind != CmdKind::SETTING;
  const uint8_t selector = control ? proto::REG_POWER : uint8_t(cmd_.setting);
  if (!waiting || a.selector != selector) {
    counters_.stray_acks++;
    return;
  }
  const bool was_timeout = cmd_.state == CmdState::TIMEOUT;
  cmd_.ack_status = a.status;
  cmd_.ack_raw = a.raw;
  cmd_.done_at = now;
  if (control) {
    if (proto::control_ack_ok(f, cmd_.frame)) {
      cmd_.state = CmdState::OK;
      cmd_.late = was_timeout;
    } else {
      cmd_.state = a.error ? CmdState::REJECTED : CmdState::MISMATCH;
    }
    return;
  }
  if (proto::ack_matches(a, cmd_.setting, cmd_.raw)) {
    cmd_.state = CmdState::OK;
    cmd_.late = was_timeout;
    auto &k = known_[proto::setting_index(cmd_.setting)];
    k.known = true;
    k.raw = cmd_.raw;
    k.value = proto::setting_value(cmd_.setting, cmd_.raw);
    k.at = now;
    k.from_this_boot = true;
    if (proto::is_offline(cmd_.setting))
      offline_event_ = true;
  } else if (a.error) {
    cmd_.state = CmdState::REJECTED;  // the rectifier refused it: nothing changed
  } else {
    cmd_.state = CmdState::MISMATCH;  // success with a different value: unknown, needs clearing
  }
}

// ---------------------------------------------------------------- RX
void Controller::note_id_(const proto::Frame &f, uint32_t now) {
  IdStat *slot = nullptr;
  for (size_t i = 0; i < id_count_; i++) {
    if (ids_[i].id == f.id) {
      slot = &ids_[i];
      break;
    }
  }
  if (slot == nullptr) {
    if (id_count_ < MAX_IDS) {
      slot = &ids_[id_count_++];
    } else {
      slot = &ids_[0];  // table full: reuse the least recently seen entry
      for (size_t i = 1; i < id_count_; i++)
        if (int32_t(ids_[i].last_at - slot->last_at) < 0)
          slot = &ids_[i];
    }
    *slot = IdStat{};
    slot->id = f.id;
  }
  slot->count++;
  slot->last_at = now;
  std::memcpy(slot->data, f.data, sizeof(slot->data));
}

void Controller::integrate_(uint32_t now) {
  if (!fresh(Field::OUTPUT_CURRENT, now) || !fresh(Field::OUTPUT_POWER, now)) {
    integ_started_ = false;
    return;
  }
  if (integ_started_) {
    const uint32_t dt = uint32_t(now - integ_at_);
    if (dt <= INTEGRATE_MAX_GAP_MS) {
      const double a = proto::field_value(Field::OUTPUT_CURRENT, fields_[size_t(Field::OUTPUT_CURRENT)].raw);
      const double w = proto::field_value(Field::OUTPUT_POWER, fields_[size_t(Field::OUTPUT_POWER)].raw);
      ah_ += a * double(dt) / 3.6e6;
      wh_ += w * double(dt) / 3.6e6;
    }
  }
  integ_started_ = true;
  integ_at_ = now;
}

void Controller::on_frame(const proto::Frame &f, uint32_t now) {
  counters_.frames_rx++;
  const FrameKind kind = proto::classify(f);
  if (kind == FrameKind::INVALID) {
    counters_.invalid_frames++;
    return;
  }
  note_id_(f, now);
  bool not_ready = false;
  switch (kind) {
    case FrameKind::TELEMETRY: {
      Field field;
      uint32_t raw;
      if (!proto::decode_telemetry(f, &field, &raw)) {
        counters_.unknown_fields++;
        break;
      }
      counters_.telemetry_frames++;
      auto &s = fields_[size_t(field)];
      s.seen = true;
      s.raw = raw;
      s.at = now;
      if (field == Field::OUTPUT_VOLTAGE) {
        const double v = proto::field_value(field, raw);
        on_output_voltage_(v, now);
      }
      break;
    }
    case FrameKind::TELEMETRY_END: {
      uint64_t bits;
      if (proto::decode_status_bits(f, &bits)) {
        status_bits_ = bits;
        status_bits_seen_ = true;
      }
      integrate_(now);
      break;
    }
    case FrameKind::INFO: {
      proto::InfoPart p;
      if (proto::decode_info(f, &p)) {
        info_.any = true;
        switch (p.reg) {
          case 1: {
            const double n = proto::nominal_current_a(p);
            if (n >= 10.0 && n <= 200.0) {
              info_.nominal_a = n;
              info_.has_nominal = true;
            }
            break;
          }
          case 2:
            std::memcpy(info_.serial, p.bytes, 6);
            info_.has_serial = true;
            break;
          case 3:
          case 4:
            for (int i = 0; i < 6; i++) {
              const char c = char(p.bytes[i]);
              info_.barcode[(p.reg - 3) * 6 + i] = (c >= 0x20 && c < 0x7F) ? c : '?';
            }
            break;
          case 5:
            info_.hw_version = proto::be16(&p.bytes[0]);
            info_.dcdc_version = proto::be16(&p.bytes[2]);
            info_.pfc_version = proto::be16(&p.bytes[4]);
            info_.has_versions = true;
            break;
          case 6:
            info_.slot_top = p.bytes[0];
            info_.slot_bottom = p.bytes[1];
            info_.has_slot = true;
            break;
          default:
            break;
        }
        if (proto::is_last_part(f))
          info_.complete = true;
      }
      break;
    }
    case FrameKind::ELABEL: {
      uint16_t part;
      const uint8_t *text;
      if (proto::decode_elabel(f, &part, &text) && !elabel_.complete) {
        const size_t off = size_t(part - 1) * 6;
        for (size_t i = 0; i < 6; i++) {
          if (off + i >= ELABEL_MAX) {
            elabel_.overflow = true;
            break;
          }
          const char c = char(text[i]);
          if (c == '\0')
            break;
          elabel_.text[off + i] = (c == '\r' || c == '\n' || (c >= 0x20 && c < 0x7F)) ? c : '?';
          if (off + i + 1 > elabel_.len)
            elabel_.len = off + i + 1;
        }
        if (proto::is_last_part(f)) {
          for (size_t i = 0; i < elabel_.len; i++)
            if (elabel_.text[i] == '\0')
              elabel_.text[i] = '?';  // a lost part
          elabel_.text[elabel_.len] = '\0';
          elabel_.complete = true;
        }
      }
      break;
    }
    case FrameKind::GET_RESP: {
      proto::GetResp g;
      if (proto::decode_get(f, &g)) {
        for (auto &p : probes_) {
          if (p.reg == g.reg && p.sent) {
            p.answered = true;
            p.status = g.status;
            std::memcpy(p.value, g.value, 6);
          }
        }
      }
      break;
    }
    case FrameKind::SET_ACK:
      on_ack_(f, now);
      break;
    case FrameKind::CURRENT_SAMPLE: {
      counters_.unsolicited_rx++;
      proto::CurrentSample cs;
      if (proto::decode_current_sample(f, &cs)) {
        ready_seen_ = true;
        ready_ = cs.ready;
        load_raw_ = cs.load_raw;
        if (!cs.ready)
          not_ready = true;
      }
      break;
    }
    case FrameKind::STATUS:
      counters_.unsolicited_rx++;
      break;
    case FrameKind::OWN_TX_ID:
      counters_.foreign_tx_ids++;
      return;  // not from the rectifier
    case FrameKind::UNKNOWN_ID:
    default:
      counters_.unknown_ids++;
      break;
  }
  any_rx_ = true;
  last_rx_at_ = now;
  // Hold-off timer: the rectifier must be heard without a gap, and not report "not ready".
  if (not_ready) {
    heard_ = false;
  } else {
    if (!heard_ || uint32_t(now - heard_last_) > cfg_.holdoff_gap_ms) {
      heard_ = true;
      heard_since_ = now;
    }
    heard_last_ = now;
  }
}

// ---------------------------------------------------------------- state
bool Controller::fresh(Field f, uint32_t now) const {
  const auto &s = fields_[size_t(f)];
  return s.seen && uint32_t(now - s.at) <= cfg_.stale_ms;
}

bool Controller::telemetry_valid(uint32_t now) const {
  if (released_ || !holdoff_done_)
    return false;
  for (Field f : ESSENTIAL)
    if (!fresh(f, now))
      return false;
  return true;
}

int64_t Controller::telemetry_age_ms(uint32_t now) const {
  uint32_t oldest = 0;
  for (Field f : ESSENTIAL) {
    const auto &s = fields_[size_t(f)];
    if (!s.seen)
      return -1;
    const uint32_t age = uint32_t(now - s.at);
    if (age > oldest)
      oldest = age;
  }
  return int64_t(oldest);
}

CanState Controller::state(uint32_t now) const {
  if (released_)
    return CanState::RELEASED;
  if (!holdoff_done_)
    return CanState::HOLDOFF;
  if (bus_off_)
    return CanState::BUS_OFF;
  if (telemetry_valid(now))
    return CanState::ONLINE;
  if (uint32_t(now - polling_since_) <= cfg_.stale_ms)
    return CanState::STARTING;
  return CanState::STALE;
}

}  // namespace r4850
