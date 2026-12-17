// Huawei R4850G2 CAN protocol: pure codecs, no ESPHome or ESP-IDF headers (host-testable).
//
// Sources (facts only, independent implementation; see docs/CAN-PROTOCOL.md):
//  - Craig Peacock's GPL-3.0 r4850.c (github.com/craigpeacock/Huawei_R4850G2_CAN)
//  - patagonaa/huawei-r48xx protocol documentation (MIT), tested on R4850G2
//  - beyondlogic.org R4850G2 review
//
// Classical CAN 2.0B, 125 kbit/s, 29-bit extended IDs, DLC 8.
// ID layout (patagonaa): bits 28-23 protocol (0x21 controller<->PSU), 22-16 address,
// 15-8 command, 7 direction (1 = to PSU), 6-1 group/sw-address (0x3F), 0 "more data follows".
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace r4850 {
namespace proto {

// ---- CAN IDs (without any driver flag bits), PSU address 1 ----
constexpr uint32_t ID_POLL = 0x108040FE;            // TX: telemetry request, eight zero bytes
constexpr uint32_t ID_TELEMETRY = 0x1081407F;       // RX: one telemetry register per frame
constexpr uint32_t ID_TELEMETRY_END = 0x1081407E;   // RX: last frame of the set: 01 83 = alarm/status bits
constexpr uint32_t ID_INFO_REQ = 0x108150FE;        // TX: info request (serial, barcode, versions)
constexpr uint32_t ID_INFO = 0x1081507F;            // RX: info register
constexpr uint32_t ID_INFO_END = 0x1081507E;        // RX: last info register
constexpr uint32_t ID_ELABEL_REQ = 0x1081D2FE;      // TX: E-label request (ASCII board properties)
constexpr uint32_t ID_ELABEL = 0x1081D27F;          // RX: E-label part
constexpr uint32_t ID_ELABEL_END = 0x1081D27E;      // RX: last E-label part
constexpr uint32_t ID_SET = 0x108180FE;             // TX: register set
constexpr uint32_t ID_SET_ACK = 0x1081807E;         // RX: register set response
constexpr uint32_t ID_GET = 0x108182FE;             // TX: register get
constexpr uint32_t ID_GET_RESP = 0x1081827E;        // RX: register get response
constexpr uint32_t ID_CURRENT_SAMPLE = 0x1001117E;  // RX: unsolicited 00 01: ready + output load
constexpr uint32_t ID_STATUS = 0x108111FE;          // RX: unsolicited 00 03: active + load
constexpr uint32_t ID_STATUS_2 = 0x100011FE;        // RX: unsolicited 00 02: load (PSU to PSU)
constexpr uint32_t ID_STATUS_3 = 0x108081FE;        // RX: unsolicited status (undecoded)

constexpr uint8_t FRAME_LEN = 8;
constexpr uint32_t EXT_ID_MASK = 0x1FFFFFFF;

// ---- HARD RULE: output voltage limits (see AGENTS.md) ----
// Equipment on this PSU has a 50 V absolute maximum input. Compile-time constants on purpose:
// no configuration, API call or UI can raise them. No voltage setpoint (online or offline)
// above HARD_MAX_VOLTAGE_V can be encoded.
constexpr double HARD_MAX_VOLTAGE_V = 48.0;
constexpr uint16_t HARD_MAX_VOLTAGE_RAW = 49152;  // 48.0 * 1024
// Measured output above this while polling trips the gateway into release (latched).
constexpr double OVERVOLTAGE_TRIP_V = 48.8;
static_assert(HARD_MAX_VOLTAGE_V < OVERVOLTAGE_TRIP_V && OVERVOLTAGE_TRIP_V < 49.0, "voltage limits");
static_assert(HARD_MAX_VOLTAGE_RAW == uint16_t(HARD_MAX_VOLTAGE_V * 1024), "raw limit");
// Ranges the rectifier itself accepts (beyondlogic / patagonaa). Offline minimum is 48.0 V, so with
// the hard cap the offline voltage can only be 48.0 V.
constexpr double ONLINE_VOLTAGE_MIN_V = 41.5;
constexpr double OFFLINE_VOLTAGE_MIN_V = 48.0;
// Current: raw = amps * 20, as in Craig Peacock's r4850.c (MAX_CURRENT_MULTIPLIER 20), which the
// I verified as accurate on my unit. Other sources use 30 (or a ratio of the nominal
// current, 1024 per 100 %). 20 is the conservative choice: for a given request it sends the
// lowest raw value, so any error makes the real limit lower, never higher.
constexpr double CURRENT_RAW_PER_A = 20.0;
constexpr uint16_t CURRENT_RAW_MAX = 1250;  // what the rectifier accepts (122 % of 1024)

struct Frame {
  uint32_t id{0};
  bool extended{true};
  bool rtr{false};
  uint8_t len{0};
  uint8_t data[8]{};
};

// ---- explicit big-endian helpers (no unaligned casts) ----
inline uint32_t be32(const uint8_t *p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
inline uint16_t be16(const uint8_t *p) { return uint16_t((uint16_t(p[0]) << 8) | uint16_t(p[1])); }

// ---- frame classification ----
enum class FrameKind : uint8_t {
  INVALID,         // not extended, RTR, wrong DLC or ID out of 29-bit range
  TELEMETRY,
  TELEMETRY_END,
  INFO,            // ID_INFO or ID_INFO_END
  ELABEL,          // ID_ELABEL or ID_ELABEL_END
  SET_ACK,
  GET_RESP,
  CURRENT_SAMPLE,
  STATUS,
  OWN_TX_ID,       // one of the IDs this gateway transmits (another controller on the bus?)
  UNKNOWN_ID,
};

inline FrameKind classify(const Frame &f) {
  if (!f.extended || f.rtr || f.len != FRAME_LEN || (f.id & ~EXT_ID_MASK) != 0)
    return FrameKind::INVALID;
  switch (f.id) {
    case ID_TELEMETRY: return FrameKind::TELEMETRY;
    case ID_TELEMETRY_END: return FrameKind::TELEMETRY_END;
    case ID_INFO:
    case ID_INFO_END: return FrameKind::INFO;
    case ID_ELABEL:
    case ID_ELABEL_END: return FrameKind::ELABEL;
    case ID_SET_ACK: return FrameKind::SET_ACK;
    case ID_GET_RESP: return FrameKind::GET_RESP;
    case ID_CURRENT_SAMPLE: return FrameKind::CURRENT_SAMPLE;
    case ID_STATUS:
    case ID_STATUS_2:
    case ID_STATUS_3: return FrameKind::STATUS;
    case ID_POLL:
    case ID_SET:
    case ID_GET:
    case ID_INFO_REQ:
    case ID_ELABEL_REQ: return FrameKind::OWN_TX_ID;
    default: return FrameKind::UNKNOWN_ID;
  }
}
inline bool is_last_part(const Frame &f) { return (f.id & 1u) == 0; }

// ---- telemetry ----
// Order is shared with sensor.py (FIELDS indices): append only.
enum class Field : uint8_t {
  INPUT_POWER,
  INPUT_FREQUENCY,
  INPUT_CURRENT,
  OUTPUT_POWER,
  EFFICIENCY,
  OUTPUT_VOLTAGE,
  MAX_OUTPUT_CURRENT,  // current limit in effect, raw (amps = raw / CURRENT_RAW_PER_A)
  INPUT_VOLTAGE,
  OUTPUT_TEMPERATURE,
  INPUT_TEMPERATURE,
  OUTPUT_CURRENT,      // 0x81: fast / unfiltered
  OUTPUT_CURRENT_ALT,  // 0x82: slow / filtered (patagonaa)
  OPERATING_HOURS,     // 0x0E: hours
  COUNT,
};
constexpr size_t FIELD_COUNT = size_t(Field::COUNT);

struct FieldInfo {
  uint8_t selector;
  const char *key;    // JSON key in the REST API
  const char *name;   // human-readable name
  const char *unit;
};

inline const FieldInfo &field_info(Field f) {
  static const FieldInfo TABLE[FIELD_COUNT] = {
      {0x70, "input_power_w", "Input Power", "W"},
      {0x71, "input_frequency_hz", "Input Frequency", "Hz"},
      {0x72, "input_current_a", "Input Current", "A"},
      {0x73, "output_power_w", "Output Power", "W"},
      {0x74, "efficiency_pct", "Efficiency", "%"},
      {0x75, "output_voltage_v", "Output Voltage", "V"},
      {0x76, "max_output_current_raw", "Max Output Current (raw)", ""},
      {0x78, "input_voltage_v", "Input Voltage", "V"},
      {0x7F, "output_temperature_c", "Output Temperature", "°C"},
      {0x80, "input_temperature_c", "Input Temperature", "°C"},
      {0x81, "output_current_a", "Output Current", "A"},
      {0x82, "output_current_filtered_a", "Output Current (filtered)", "A"},
      {0x0E, "operating_hours", "Operating Hours", "h"},
  };
  return TABLE[size_t(f) < FIELD_COUNT ? size_t(f) : 0];
}

// Returns false for an unknown selector.
inline bool field_from_selector(uint8_t selector, Field *out) {
  for (size_t i = 0; i < FIELD_COUNT; i++) {
    if (field_info(Field(i)).selector == selector) {
      *out = Field(i);
      return true;
    }
  }
  return false;
}

// Telemetry frame: byte 0..1 = register (01 xx), bytes 4..7 = big-endian raw value.
// Returns false if the frame is not a valid telemetry frame or the register is unknown
// (*selector_out is still set for a valid frame with an unknown register).
inline bool decode_telemetry(const Frame &f, Field *field, uint32_t *raw, uint8_t *selector_out = nullptr) {
  if (classify(f) != FrameKind::TELEMETRY)
    return false;
  if (selector_out != nullptr)
    *selector_out = f.data[1];
  if (f.data[0] != 0x01 || !field_from_selector(f.data[1], field))
    return false;
  *raw = be32(&f.data[4]);
  return true;
}

// Engineering value for a raw telemetry word. Temperatures are read as signed 32-bit (identical to
// the reference for positive values; two's complement below 0 °C is an unverified assumption).
// MAX_OUTPUT_CURRENT and OPERATING_HOURS return the raw value unchanged.
inline double field_value(Field f, uint32_t raw) {
  switch (f) {
    case Field::EFFICIENCY: return double(raw) / 1024.0 * 100.0;
    case Field::MAX_OUTPUT_CURRENT:
    case Field::OPERATING_HOURS: return double(raw);
    case Field::OUTPUT_TEMPERATURE:
    case Field::INPUT_TEMPERATURE: return double(int32_t(raw)) / 1024.0;
    default: return double(raw) / 1024.0;
  }
}

// Telemetry end frame (0x1081407E, register 01 83): alarm/status bits in bytes 2..7 (undecoded).
inline bool decode_status_bits(const Frame &f, uint64_t *bits) {
  if (classify(f) != FrameKind::TELEMETRY_END || f.data[0] != 0x01 || f.data[1] != 0x83)
    return false;
  uint64_t v = 0;
  for (int i = 2; i < 8; i++)
    v = (v << 8) | f.data[i];
  *bits = v;
  return true;
}

// ---- unsolicited 0x1001117E, register 00 01: byte 3 = 0 ready / 1 not ready,
// bytes 6..7 = output load as a ratio of nominal current (/1024) ----
struct CurrentSample {
  bool ready{false};
  uint16_t load_raw{0};
};
inline bool decode_current_sample(const Frame &f, CurrentSample *out) {
  if (classify(f) != FrameKind::CURRENT_SAMPLE || f.data[0] != 0x00 || f.data[1] != 0x01)
    return false;
  out->ready = f.data[3] == 0;
  out->load_raw = be16(&f.data[6]);
  return true;
}

// ---- info response (0x1081507x): register 00 0n ----
struct InfoPart {
  uint8_t reg{0};      // 1..6
  uint8_t bytes[6]{};  // data[2..7]
};
inline bool decode_info(const Frame &f, InfoPart *out) {
  if (classify(f) != FrameKind::INFO || f.data[0] != 0x00 || f.data[1] == 0 || f.data[1] > 6)
    return false;
  out->reg = f.data[1];
  for (int i = 0; i < 6; i++)
    out->bytes[i] = f.data[2 + i];
  return true;
}
// Register 00 01 "module characteristic data": nominal current = (bytes 4..5 & 0x3FF) / 2.
// R4850G2 example from patagonaa: 00 01 00 00 40 68 0E 27 -> 52 A.
inline double nominal_current_a(const InfoPart &p) {
  return double(be16(&p.bytes[2]) & 0x3FF) / 2.0;
}

// ---- E-label response (0x1081D27x): bytes 0..1 = part number (1-based), 2..7 = ASCII ----
inline bool decode_elabel(const Frame &f, uint16_t *part, const uint8_t **text) {
  if (classify(f) != FrameKind::ELABEL)
    return false;
  *part = be16(&f.data[0]);
  *text = &f.data[2];
  return *part != 0;
}

// ---- requests ----
inline Frame make_request(uint32_t id, uint8_t b0 = 0, uint8_t b1 = 0) {
  Frame f;
  f.id = id;
  f.extended = true;
  f.rtr = false;
  f.len = FRAME_LEN;
  f.data[0] = b0;
  f.data[1] = b1;
  return f;  // rest zero
}
inline Frame make_poll() { return make_request(ID_POLL); }
inline Frame make_info_request() { return make_request(ID_INFO_REQ); }
inline Frame make_elabel_request() { return make_request(ID_ELABEL_REQ); }
inline Frame make_get_request(uint8_t reg) { return make_request(ID_GET, 0x01, reg); }

// ---- standby (register set 01 32), EXPERIMENTAL ----
// patagonaa: `01 32 00 xx 00 00 00 00`, xx 00 = on, 01 = standby; not marked persistent. Huawei's
// guide (0x132): "used for normal single power on/off operation". Only standby is ever built: it
// can only switch the output off. The gateway runs from that output, so it switches itself off
// too; a mains power cycle brings both back.
constexpr uint8_t REG_STANDBY = 0x32;
inline Frame make_standby_request() {
  Frame f = make_request(ID_SET, 0x01, REG_STANDBY);
  f.data[3] = 0x01;
  return f;
}
// Success for a control command: status 0x01 and the request echoed (bytes 1..7).
inline bool control_ack_ok(const Frame &ack, const Frame &req) {
  if (classify(ack) != FrameKind::SET_ACK || ack.data[0] != 0x01)
    return false;
  for (int i = 1; i < 8; i++)
    if (ack.data[i] != req.data[i])
      return false;
  return true;
}
inline bool standby_ack_ok(const Frame &ack) { return control_ack_ok(ack, make_standby_request()); }

// ---- emergency shutdown (register set 01 31), TEST ONLY ----
// Huawei's guide (0x131): "Emergency shutdown control", 0x00 = default, 0x01 = shutdown. Not
// documented for the R4850G2 anywhere I found. Same layout as 01 32: `01 31 00 xx 00 00 00 00`.
// Built only to test how my unit behaves; both values switch the output off or leave it as is,
// neither changes a voltage or current setting.
constexpr uint8_t REG_EMERGENCY = 0x31;
inline Frame make_emergency_request(bool shutdown) {
  Frame f = make_request(ID_SET, 0x01, REG_EMERGENCY);
  f.data[3] = shutdown ? 0x01 : 0x00;
  return f;
}

// ---- settings (register set 01 0x) ----
enum class Setting : uint8_t {
  ONLINE_VOLTAGE = 0x00,
  OFFLINE_VOLTAGE = 0x01,   // non-volatile (written to the rectifier's memory)
  ONLINE_CURRENT = 0x03,
  OFFLINE_CURRENT = 0x04,   // non-volatile
};
constexpr Setting ALL_SETTINGS[] = {Setting::ONLINE_VOLTAGE, Setting::OFFLINE_VOLTAGE, Setting::ONLINE_CURRENT,
                                    Setting::OFFLINE_CURRENT};
constexpr size_t SETTING_COUNT = 4;

inline bool is_current(Setting s) { return s == Setting::ONLINE_CURRENT || s == Setting::OFFLINE_CURRENT; }
inline bool is_offline(Setting s) { return s == Setting::OFFLINE_VOLTAGE || s == Setting::OFFLINE_CURRENT; }
inline size_t setting_index(Setting s) {
  switch (s) {
    case Setting::ONLINE_VOLTAGE: return 0;
    case Setting::OFFLINE_VOLTAGE: return 1;
    case Setting::ONLINE_CURRENT: return 2;
    default: return 3;
  }
}
inline const char *setting_key(Setting s) {
  switch (s) {
    case Setting::ONLINE_VOLTAGE: return "online_voltage";
    case Setting::OFFLINE_VOLTAGE: return "offline_voltage";
    case Setting::ONLINE_CURRENT: return "online_current";
    default: return "offline_current";
  }
}

enum class EncodeError : uint8_t {
  OK,
  NOT_FINITE,
  NEGATIVE,
  BELOW_RANGE,               // under what the rectifier accepts
  ABOVE_RANGE,               // current above 122 % of nominal
  ABOVE_HARD_VOLTAGE_LIMIT,  // voltage above HARD_MAX_VOLTAGE_V: never encoded
};
inline const char *encode_error_str(EncodeError e) {
  switch (e) {
    case EncodeError::OK: return "ok";
    case EncodeError::NOT_FINITE: return "not_finite";
    case EncodeError::NEGATIVE: return "negative";
    case EncodeError::BELOW_RANGE: return "below_range";
    case EncodeError::ABOVE_RANGE: return "above_range";
    case EncodeError::ABOVE_HARD_VOLTAGE_LIMIT: return "above_hard_voltage_limit";
  }
  return "error";
}

// Raw value -> engineering value for a setting (voltage V, current A).
inline double setting_value(Setting s, uint32_t raw) {
  return is_current(s) ? double(raw) / CURRENT_RAW_PER_A : double(raw) / 1024.0;
}
inline double current_limit_a(uint32_t raw) { return double(raw) / CURRENT_RAW_PER_A; }

// Payload 01 <register> 00 00 00 00 <hi> <lo>.
// Voltage raw = V * 1024. Current raw = A * CURRENT_RAW_PER_A.
// Rounding: truncation toward zero, like the reference (never above the request), with a 1e-6
// tolerance so 10.05 A * 20 = 200.99999.. encodes as 201, not 200.
// The voltage hard cap is checked here, at the lowest layer, so no caller can bypass it.
inline EncodeError encode_setting(Setting s, double value, Frame *out, uint16_t *raw_out = nullptr) {
  if (!std::isfinite(value))
    return EncodeError::NOT_FINITE;
  if (value < 0.0)
    return EncodeError::NEGATIVE;
  double scaled;
  if (is_current(s)) {
    scaled = std::floor(value * CURRENT_RAW_PER_A + 1e-6);
    if (scaled > double(CURRENT_RAW_MAX))
      return EncodeError::ABOVE_RANGE;
  } else {
    if (value > HARD_MAX_VOLTAGE_V)
      return EncodeError::ABOVE_HARD_VOLTAGE_LIMIT;
    const double min_v = is_offline(s) ? OFFLINE_VOLTAGE_MIN_V : ONLINE_VOLTAGE_MIN_V;
    if (value < min_v)
      return EncodeError::BELOW_RANGE;
    scaled = std::floor(value * 1024.0 + 1e-6);
    if (scaled > double(HARD_MAX_VOLTAGE_RAW))
      return EncodeError::ABOVE_HARD_VOLTAGE_LIMIT;  // belt and braces on the encoded value
  }
  const uint16_t raw = uint16_t(scaled);
  Frame f;
  f.id = ID_SET;
  f.extended = true;
  f.rtr = false;
  f.len = FRAME_LEN;
  f.data[0] = 0x01;
  f.data[1] = uint8_t(s);
  f.data[6] = uint8_t(raw >> 8);
  f.data[7] = uint8_t(raw & 0xFF);
  *out = f;
  if (raw_out != nullptr)
    *raw_out = raw;
  return EncodeError::OK;
}

// Set response: identical to the request on success; byte 0 differs (0x21 per reference) on error.
struct Ack {
  uint8_t status{0};     // byte 0 (0x01 = success)
  uint8_t selector{0};
  bool error{false};
  uint32_t raw{0};       // bytes 4..7 big-endian
};

inline bool decode_ack(const Frame &f, Ack *out) {
  if (classify(f) != FrameKind::SET_ACK)
    return false;
  out->status = f.data[0];
  out->selector = f.data[1];
  out->error = f.data[0] != 0x01;
  out->raw = be32(&f.data[4]);
  return true;
}

// True only for a success ACK for exactly this register and raw value.
inline bool ack_matches(const Ack &a, Setting s, uint16_t raw) {
  return !a.error && a.selector == uint8_t(s) && a.raw == uint32_t(raw);
}

// Get response (0x1081827E): byte 0 status (0x01 = ok, per the set-response convention; others =
// error), byte 1 register, bytes 2..7 value.
struct GetResp {
  uint8_t status{0};
  uint8_t reg{0};
  uint8_t value[6]{};
};
inline bool decode_get(const Frame &f, GetResp *out) {
  if (classify(f) != FrameKind::GET_RESP)
    return false;
  out->status = f.data[0];
  out->reg = f.data[1];
  for (int i = 0; i < 6; i++)
    out->value[i] = f.data[2 + i];
  return true;
}

}  // namespace proto
}  // namespace r4850
