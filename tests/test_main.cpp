// Host unit tests for the pure protocol codec and the rectifier controller (fake transport).
// Build and run: tests/run.sh
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "controller.h"
#include "json_body.h"
#include "protocol.h"

using namespace r4850;
using namespace r4850::proto;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                       \
  do {                                                                    \
    g_checks++;                                                           \
    if (!(cond)) {                                                        \
      g_failures++;                                                       \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
    }                                                                     \
  } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))

static Frame frame(uint32_t id, std::initializer_list<uint8_t> bytes) {
  Frame f;
  f.id = id;
  f.extended = true;
  f.rtr = false;
  f.len = uint8_t(bytes.size());
  size_t i = 0;
  for (uint8_t b : bytes)
    if (i < 8)
      f.data[i++] = b;
  return f;
}

static bool data_is(const Frame &f, std::initializer_list<uint8_t> bytes) {
  if (f.len != bytes.size())
    return false;
  size_t i = 0;
  for (uint8_t b : bytes)
    if (f.data[i++] != b)
      return false;
  return true;
}

// ---------------------------------------------------------------- protocol
static void test_poll_vector() {
  Frame f = make_poll();
  CHECK(f.id == 0x108040FE);
  CHECK(f.extended && !f.rtr);
  CHECK(data_is(f, {0, 0, 0, 0, 0, 0, 0, 0}));
}

static void test_setpoint_vectors() {
  Frame f;
  uint16_t raw = 0;
  CHECK(encode_setting(Setting::ONLINE_VOLTAGE, 48.0, &f, &raw) == EncodeError::OK);
  CHECK(f.id == 0x108180FE && f.extended && !f.rtr);
  CHECK(data_is(f, {0x01, 0x00, 0, 0, 0, 0, 0xC0, 0x00}));
  CHECK(raw == 0xC000);
  CHECK(encode_setting(Setting::OFFLINE_VOLTAGE, 48.0, &f, &raw) == EncodeError::OK);
  CHECK(data_is(f, {0x01, 0x01, 0, 0, 0, 0, 0xC0, 0x00}));
  // current: amps * 20 (r4850.c MAX_CURRENT_MULTIPLIER)
  CHECK(encode_setting(Setting::ONLINE_CURRENT, 10.0, &f) == EncodeError::OK);
  CHECK(data_is(f, {0x01, 0x03, 0, 0, 0, 0, 0x00, 0xC8}));
  CHECK(encode_setting(Setting::OFFLINE_CURRENT, 10.0, &f) == EncodeError::OK);
  CHECK(data_is(f, {0x01, 0x04, 0, 0, 0, 0, 0x00, 0xC8}));
  // the C tool's "of 56.50A Max" for 01 76 ... 04 6A
  CHECK_NEAR(current_limit_a(0x046A), 56.5, 1e-9);
  CHECK_NEAR(setting_value(Setting::OFFLINE_CURRENT, 200), 10.0, 1e-9);
  CHECK_NEAR(setting_value(Setting::OFFLINE_VOLTAGE, 0xC000), 48.0, 1e-9);
}

static void test_setpoint_rounding_and_errors() {
  Frame f;
  uint16_t raw = 0;
  // truncation (never above the request), with float tolerance
  CHECK(encode_setting(Setting::ONLINE_CURRENT, 10.05, &f, &raw) == EncodeError::OK && raw == 201);
  CHECK(encode_setting(Setting::ONLINE_CURRENT, 10.07, &f, &raw) == EncodeError::OK && raw == 201);
  CHECK(encode_setting(Setting::ONLINE_VOLTAGE, 47.9, &f, &raw) == EncodeError::OK && raw == 49049);
  CHECK(encode_setting(Setting::ONLINE_CURRENT, 0.0, &f, &raw) == EncodeError::OK && raw == 0);
  CHECK(encode_setting(Setting::ONLINE_CURRENT, 62.5, &f, &raw) == EncodeError::OK && raw == 1250);

  CHECK(encode_setting(Setting::ONLINE_VOLTAGE, NAN, &f) == EncodeError::NOT_FINITE);
  CHECK(encode_setting(Setting::ONLINE_VOLTAGE, INFINITY, &f) == EncodeError::NOT_FINITE);
  CHECK(encode_setting(Setting::ONLINE_VOLTAGE, -1.0, &f) == EncodeError::NEGATIVE);
  CHECK(encode_setting(Setting::OFFLINE_CURRENT, -0.1, &f) == EncodeError::NEGATIVE);
  CHECK(encode_setting(Setting::ONLINE_CURRENT, 62.6, &f) == EncodeError::ABOVE_RANGE);
  CHECK(encode_setting(Setting::OFFLINE_CURRENT, 4000.0, &f) == EncodeError::ABOVE_RANGE);
  CHECK(encode_setting(Setting::ONLINE_VOLTAGE, 0.0, &f) == EncodeError::BELOW_RANGE);
  CHECK(encode_setting(Setting::ONLINE_VOLTAGE, 41.4, &f) == EncodeError::BELOW_RANGE);
  CHECK(encode_setting(Setting::ONLINE_VOLTAGE, 41.5, &f) == EncodeError::OK);
  // offline voltage: the rectifier's minimum is 48.0 V, so with the cap only 48.0 V is possible
  CHECK(encode_setting(Setting::OFFLINE_VOLTAGE, 47.99, &f) == EncodeError::BELOW_RANGE);
  CHECK(encode_setting(Setting::OFFLINE_VOLTAGE, 45.0, &f) == EncodeError::BELOW_RANGE);
}

// HARD RULE: no voltage setpoint (online or offline) above 48.0 V, ever.
static void test_hard_voltage_cap() {
  Frame f;
  uint16_t raw = 0;
  CHECK(HARD_MAX_VOLTAGE_V == 48.0);
  CHECK(OVERVOLTAGE_TRIP_V > HARD_MAX_VOLTAGE_V && OVERVOLTAGE_TRIP_V < 49.0);
  for (Setting s : {Setting::ONLINE_VOLTAGE, Setting::OFFLINE_VOLTAGE}) {
    CHECK(encode_setting(s, 48.0, &f, &raw) == EncodeError::OK && raw == 49152);
    const double above[] = {48.0001, 48.001, 48.1, 48.5, 49.0, 50.0, 53.5, 58.5, 63.999, 64.0, 1e9};
    for (double v : above) {
      Frame g;
      g.id = 0xDEAD;
      raw = 7;
      CHECK(encode_setting(s, v, &g, &raw) == EncodeError::ABOVE_HARD_VOLTAGE_LIMIT);
      CHECK(g.id == 0xDEAD && raw == 7);  // outputs untouched on refusal
    }
    // sweep every raw voltage word: nothing above 49152 is ever produced
    for (uint32_t r = 0; r <= 65535; r += 7) {
      Frame g;
      uint16_t out = 0;
      if (encode_setting(s, r / 1024.0, &g, &out) == EncodeError::OK)
        CHECK(out <= HARD_MAX_VOLTAGE_RAW && be16(&g.data[6]) <= HARD_MAX_VOLTAGE_RAW &&
              g.data[4] == 0 && g.data[5] == 0);
    }
  }
  // the cap does not apply to current (different unit), which has its own range
  CHECK(encode_setting(Setting::ONLINE_CURRENT, 50.0, &f) == EncodeError::OK);
  // the only voltage registers that can be encoded are 01 00 / 01 01 (never OVP 01 02)
  for (Setting s : ALL_SETTINGS) {
    if (encode_setting(s, 48.0, &f) == EncodeError::OK)
      CHECK(f.data[1] != 0x02);
  }
}

static void test_telemetry_vector() {
  Field field;
  uint32_t raw;
  Frame f = frame(0x1081407F, {0x01, 0x75, 0, 0, 0, 0, 0xD5, 0xC8});
  CHECK(classify(f) == FrameKind::TELEMETRY);
  CHECK(decode_telemetry(f, &field, &raw));
  CHECK(field == Field::OUTPUT_VOLTAGE);
  CHECK(raw == 0xD5C8);
  CHECK_NEAR(field_value(field, raw), 53.4453125, 1e-9);
}

static void test_telemetry_fields() {
  // every documented selector decodes to its field
  const struct { uint8_t sel; Field f; } map[] = {
      {0x70, Field::INPUT_POWER},        {0x71, Field::INPUT_FREQUENCY},   {0x72, Field::INPUT_CURRENT},
      {0x73, Field::OUTPUT_POWER},       {0x74, Field::EFFICIENCY},        {0x75, Field::OUTPUT_VOLTAGE},
      {0x76, Field::MAX_OUTPUT_CURRENT}, {0x78, Field::INPUT_VOLTAGE},     {0x7F, Field::OUTPUT_TEMPERATURE},
      {0x80, Field::INPUT_TEMPERATURE},  {0x81, Field::OUTPUT_CURRENT},    {0x82, Field::OUTPUT_CURRENT_ALT},
      {0x0E, Field::OPERATING_HOURS},
  };
  for (const auto &m : map) {
    Field f;
    uint32_t raw;
    CHECK(decode_telemetry(frame(ID_TELEMETRY, {0x01, m.sel, 0, 0, 0x00, 0x01, 0x00, 0x00}), &f, &raw));
    CHECK(f == m.f);
    CHECK(raw == 0x10000);
  }
  CHECK_NEAR(field_value(Field::EFFICIENCY, 0x0398), 0x398 / 1024.0 * 100.0, 1e-9);  // ~89.8 %
  CHECK_NEAR(field_value(Field::MAX_OUTPUT_CURRENT, 400), 400.0, 1e-9);              // raw, unscaled
  CHECK_NEAR(field_value(Field::INPUT_TEMPERATURE, 27 * 1024), 27.0, 1e-9);
  CHECK_NEAR(field_value(Field::OUTPUT_TEMPERATURE, uint32_t(-5 * 1024)), -5.0, 1e-9);
  // full 32-bit raw value, explicit big-endian
  Field f;
  uint32_t raw;
  CHECK(decode_telemetry(frame(ID_TELEMETRY, {0x01, 0x70, 0, 0, 0x12, 0x34, 0x56, 0x78}), &f, &raw));
  CHECK(raw == 0x12345678);
}

static void test_invalid_frames() {
  Field field;
  uint32_t raw;
  uint8_t sel = 0;
  Frame f = frame(ID_TELEMETRY, {0x01, 0x75, 0, 0, 0, 0, 0xD5, 0xC8});

  Frame std_id = f;
  std_id.extended = false;
  CHECK(classify(std_id) == FrameKind::INVALID);
  CHECK(!decode_telemetry(std_id, &field, &raw));

  Frame rtr = f;
  rtr.rtr = true;
  CHECK(classify(rtr) == FrameKind::INVALID);

  Frame short_dlc = frame(ID_TELEMETRY, {0x01, 0x75, 0, 0, 0, 0, 0xD5});
  CHECK(classify(short_dlc) == FrameKind::INVALID);
  Frame zero_dlc = f;
  zero_dlc.len = 0;
  CHECK(classify(zero_dlc) == FrameKind::INVALID);

  Frame big_id = f;
  big_id.id = 0x3081407F;  // beyond 29 bits
  CHECK(classify(big_id) == FrameKind::INVALID);

  Frame unknown_sel = frame(ID_TELEMETRY, {0x01, 0x77, 0, 0, 0, 0, 0, 1});
  CHECK(classify(unknown_sel) == FrameKind::TELEMETRY);
  CHECK(!decode_telemetry(unknown_sel, &field, &raw, &sel));
  CHECK(sel == 0x77);

  CHECK(classify(frame(0x12345678, {0, 0, 0, 0, 0, 0, 0, 0})) == FrameKind::UNKNOWN_ID);
  CHECK(classify(frame(ID_POLL, {0, 0, 0, 0, 0, 0, 0, 0})) == FrameKind::OWN_TX_ID);
  CHECK(classify(frame(ID_SET, {1, 0, 0, 0, 0, 0, 0xC0, 0})) == FrameKind::OWN_TX_ID);
  CHECK(classify(frame(ID_CURRENT_SAMPLE, {0, 0, 0, 0, 0, 0, 0, 0})) == FrameKind::CURRENT_SAMPLE);
  CHECK(classify(frame(ID_STATUS, {0, 0, 0, 0, 0, 0, 0, 0})) == FrameKind::STATUS);
  CHECK(classify(frame(ID_STATUS_2, {0, 0, 0, 0, 0, 0, 0, 0})) == FrameKind::STATUS);
  CHECK(classify(frame(ID_STATUS_3, {0, 0, 0, 0, 0, 0, 0, 0})) == FrameKind::STATUS);
  CHECK(classify(frame(ID_ELABEL, {0, 1, 0, 0, 0, 0, 0, 0})) == FrameKind::ELABEL);
  CHECK(classify(frame(ID_ELABEL_END, {0, 1, 0, 0, 0, 0, 0, 0})) == FrameKind::ELABEL);
  CHECK(classify(frame(ID_INFO, {0, 1, 0, 0, 0, 0, 0, 0})) == FrameKind::INFO);
  CHECK(classify(frame(ID_INFO_END, {0, 1, 0, 0, 0, 0, 0, 0})) == FrameKind::INFO);
  CHECK(classify(frame(ID_GET_RESP, {1, 0, 0, 0, 0, 0, 0, 0})) == FrameKind::GET_RESP);
  CHECK(classify(frame(ID_GET, {1, 0, 0, 0, 0, 0, 0, 0})) == FrameKind::OWN_TX_ID);
  CHECK(classify(frame(ID_INFO_REQ, {0, 0, 0, 0, 0, 0, 0, 0})) == FrameKind::OWN_TX_ID);
}

static void test_acks() {
  Ack a;
  CHECK(decode_ack(frame(0x1081807E, {0x21, 0x00, 0, 0, 0, 0, 0xC0, 0x00}), &a));
  CHECK(a.error);
  CHECK(!ack_matches(a, Setting::ONLINE_VOLTAGE, 0xC000));  // error ACK is rejected

  CHECK(decode_ack(frame(0x1081807E, {0x01, 0x00, 0, 0, 0, 0, 0xC0, 0x00}), &a));
  CHECK(!a.error && a.selector == 0x00 && a.raw == 0xC000);
  CHECK(ack_matches(a, Setting::ONLINE_VOLTAGE, 0xC000));
  CHECK(!ack_matches(a, Setting::ONLINE_VOLTAGE, 0xC001));   // wrong value
  CHECK(!ack_matches(a, Setting::OFFLINE_VOLTAGE, 0xC000));  // wrong selector

  CHECK(decode_ack(frame(0x1081807E, {0x01, 0x03, 0, 0, 0, 0, 0x00, 0xC8}), &a));
  CHECK(ack_matches(a, Setting::ONLINE_CURRENT, 200));
  CHECK(!decode_ack(frame(0x1081807F, {0x01, 0x03, 0, 0, 0, 0, 0x00, 0xC8}), &a));  // wrong ID
  CHECK(!decode_ack(frame(0x1081807E, {0x01, 0x03, 0, 0, 0, 0, 0x00}), &a));        // DLC 7
}

static void test_current_sample() {
  CurrentSample cs;
  CHECK(decode_current_sample(frame(ID_CURRENT_SAMPLE, {0, 1, 0, 0, 0, 0, 0x01, 0x90}), &cs));
  CHECK(cs.ready && cs.load_raw == 400);
  CHECK(decode_current_sample(frame(ID_CURRENT_SAMPLE, {0, 1, 0, 1, 0, 0, 0, 0}), &cs));
  CHECK(!cs.ready);
  CHECK(!decode_current_sample(frame(ID_CURRENT_SAMPLE, {0, 2, 0, 0, 0, 0, 0, 0}), &cs));
}

static void test_info_and_elabel_decode() {
  InfoPart p;
  CHECK(decode_info(frame(ID_INFO, {0x00, 0x01, 0x00, 0x00, 0x40, 0x68, 0x0E, 0x27}), &p));
  CHECK(p.reg == 1);
  CHECK_NEAR(nominal_current_a(p), 52.0, 1e-9);  // patagonaa R4850G2 example
  CHECK(!decode_info(frame(ID_INFO, {0x00, 0x07, 0, 0, 0, 0, 0, 0}), &p));
  uint16_t part;
  const uint8_t *text;
  const Frame el = frame(ID_ELABEL, {0x00, 0x02, 'A', 'B', 'C', 'D', 'E', 'F'});
  CHECK(decode_elabel(el, &part, &text));
  CHECK(part == 2 && text[0] == 'A');
  uint64_t bits;
  CHECK(decode_status_bits(frame(ID_TELEMETRY_END, {0x01, 0x83, 0, 0, 0, 0, 0, 0x05}), &bits) && bits == 5);
  GetResp g;
  CHECK(decode_get(frame(ID_GET_RESP, {0x01, 0x03, 1, 2, 3, 4, 5, 6}), &g) && g.reg == 3 && g.value[5] == 6);
  CHECK(data_is(make_get_request(0x03), {0x01, 0x03, 0, 0, 0, 0, 0, 0}) && make_get_request(3).id == ID_GET);
}

// ---------------------------------------------------------------- controller (fake transport)
struct FakeBus {
  std::vector<Frame> sent;
  bool accept = true;
  Controller::SendFn fn() {
    return [this](const Frame &f) {
      sent.push_back(f);
      return accept;
    };
  }
};

static size_t count_id(const FakeBus &bus, uint32_t id) {
  size_t n = 0;
  for (const auto &f : bus.sent)
    n += f.id == id;
  return n;
}

static void feed_telemetry(Controller &c, uint32_t now, double vout = 48.0, double iout = 1.0, double vin = 230.0) {
  auto put = [&](uint8_t sel, double v) {
    uint32_t raw = uint32_t(v * 1024.0);
    c.on_frame(frame(ID_TELEMETRY, {0x01, sel, 0, 0, uint8_t(raw >> 24), uint8_t(raw >> 16), uint8_t(raw >> 8),
                                    uint8_t(raw)}),
               now);
  };
  put(0x75, vout);
  put(0x81, iout);
  put(0x78, vin);
}

static void test_released_by_default_sends_nothing() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  CHECK(c.released());
  for (uint32_t t = 0; t < 10000; t += 10)
    c.loop(t);
  CHECK(bus.sent.empty());
  CHECK(c.state(10000) == CanState::RELEASED);
  CHECK(!c.telemetry_valid(10000));
}

static void test_polling_interval() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  c.set_released(false, 5000);
  c.loop(5000);  // first poll right away
  CHECK(bus.sent.size() == 1);
  CHECK(bus.sent[0].id == ID_POLL && data_is(bus.sent[0], {0, 0, 0, 0, 0, 0, 0, 0}));
  for (uint32_t t = 5001; t < 5999; t += 7)
    c.loop(t);
  CHECK(bus.sent.size() == 1);
  c.loop(6000);
  CHECK(bus.sent.size() == 2);
  for (uint32_t t = 6001; t <= 15000; t++)
    c.loop(t);
  CHECK(bus.sent.size() == 11);
  CHECK(c.counters().polls_sent == 11);
  for (const auto &f : bus.sent)
    CHECK(f.id == ID_POLL);  // never a setpoint
}

static void test_poll_failure_counted() {
  FakeBus bus;
  bus.accept = false;
  Controller c({1000, 3000}, bus.fn());
  c.set_released(false, 0);
  c.loop(0);
  c.loop(1000);
  CHECK(c.counters().poll_failures == 2);
  CHECK(c.counters().polls_sent == 0);
}

static void test_release_stops_tx_immediately_and_rearm() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  c.set_released(false, 0);
  c.loop(0);
  feed_telemetry(c, 10);
  CHECK(c.state(20) == CanState::ONLINE);
  c.set_released(true, 500);
  size_t before = bus.sent.size();
  for (uint32_t t = 500; t < 100000; t += 50)
    c.loop(t);
  CHECK(bus.sent.size() == before);       // nothing at all while released
  CHECK(c.state(600) == CanState::RELEASED);
  CHECK(!c.telemetry_valid(600));          // released marks telemetry unavailable
  // frames still arrive (rectifier broadcasts) but do not restart TX
  c.on_frame(frame(ID_STATUS, {0, 0, 0, 0, 0, 0, 0, 0}), 1000);
  c.loop(200000);
  CHECK(bus.sent.size() == before);
  // explicit rearm: polling only
  c.set_released(false, 200000);
  c.loop(200000);
  CHECK(bus.sent.size() == before + 1);
  CHECK(bus.sent.back().id == ID_POLL);
  CHECK(c.state(200001) == CanState::STARTING);  // old samples are stale, not shown as valid
}

static void test_staleness() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  c.set_released(false, 0);
  CHECK(c.state(0) == CanState::STARTING);
  CHECK(c.telemetry_age_ms(0) == -1);
  feed_telemetry(c, 100);
  CHECK(c.state(100) == CanState::ONLINE);
  CHECK(c.telemetry_valid(3100));
  CHECK(!c.telemetry_valid(3101));
  CHECK(c.state(3101) == CanState::STALE);
  CHECK(c.telemetry_age_ms(3101) == 3001);
  CHECK(c.fresh(Field::OUTPUT_VOLTAGE, 3000));
  CHECK(!c.fresh(Field::INPUT_POWER, 3000));  // never seen
  CHECK_NEAR(field_value(Field::OUTPUT_VOLTAGE, c.sample(Field::OUTPUT_VOLTAGE).raw), 48.0, 1e-3);
  // missing one essential field keeps it invalid
  Controller d({1000, 3000}, bus.fn());
  d.set_released(false, 0);
  d.on_frame(frame(ID_TELEMETRY, {0x01, 0x75, 0, 0, 0, 0, 0xC0, 0x00}), 10);
  d.on_frame(frame(ID_TELEMETRY, {0x01, 0x81, 0, 0, 0, 0, 0x04, 0x00}), 10);
  CHECK(!d.telemetry_valid(20));
  CHECK(d.state(20) == CanState::STARTING);
  CHECK(d.state(3001) == CanState::STALE);
}

static void test_bus_off_state() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  c.set_released(false, 0);
  feed_telemetry(c, 0);
  c.set_bus_off(true);
  CHECK(c.state(10) == CanState::BUS_OFF);
  c.set_bus_off(false);
  CHECK(c.state(10) == CanState::ONLINE);
  c.set_released(true, 10);
  c.set_bus_off(true);
  CHECK(c.state(10) == CanState::RELEASED);  // release wins: nothing will be sent anyway
}

static void test_time_wrap() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  const uint32_t t0 = 0xFFFFFC00u;  // 1024 ms before wrap
  c.set_released(false, t0);
  c.loop(t0);
  feed_telemetry(c, t0);
  c.loop(t0 + 999);
  CHECK(count_id(bus, ID_POLL) == 1);
  c.loop(t0 + 1000);  // wraps past zero (a read went out at +999: 30 ms TX spacing)
  c.loop(t0 + 1030);
  CHECK(count_id(bus, ID_POLL) == 2);
  CHECK(c.telemetry_valid(t0 + 2000));
  CHECK(!c.telemetry_valid(t0 + 3001));
}

static void test_counters_and_ids() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  Frame bad = frame(ID_TELEMETRY, {1, 0x75, 0, 0, 0, 0, 0xD5, 0xC8});
  bad.extended = false;
  c.on_frame(bad, 1);
  CHECK(!c.rectifier_seen());  // invalid frames do not count as the rectifier
  CHECK(c.counters().invalid_frames == 1);
  c.on_frame(frame(ID_POLL, {0, 0, 0, 0, 0, 0, 0, 0}), 2);
  CHECK(c.counters().foreign_tx_ids == 1);
  CHECK(!c.rectifier_seen());
  c.on_frame(frame(0x1ABCDEF0, {1, 2, 3, 4, 5, 6, 7, 8}), 3);
  CHECK(c.counters().unknown_ids == 1);
  c.on_frame(frame(ID_TELEMETRY, {1, 0x77, 0, 0, 0, 0, 0, 1}), 4);
  CHECK(c.counters().unknown_fields == 1);
  c.on_frame(frame(ID_CURRENT_SAMPLE, {0, 1, 0, 0, 0, 0, 0x01, 0x90}), 5);
  CHECK(c.ready_seen() && c.ready() && c.load_raw() == 400);
  c.on_frame(frame(ID_SET_ACK, {1, 0, 0, 0, 0, 0, 0xC0, 0}), 6);
  CHECK(c.counters().acks_rx == 1);
  CHECK(c.counters().stray_acks == 1);  // no command outstanding
  CHECK(c.rectifier_seen());
  CHECK(c.last_rx_age_ms(10) == 4);
  CHECK(c.counters().frames_rx == 6);
  // id table: 5 distinct valid IDs (invalid frame not recorded)
  CHECK(c.id_count() == 5);
  // overflow evicts the least recently seen
  for (uint32_t i = 0; i < 40; i++)
    c.on_frame(frame(0x10000000 + i, {0, 0, 0, 0, 0, 0, 0, 0}), 100 + i);
  CHECK(c.id_count() == Controller::MAX_IDS);
  bool newest = false;
  for (size_t i = 0; i < c.id_count(); i++)
    if (c.ids()[i].id == 0x10000000 + 39)
      newest = true;
  CHECK(newest);
}

static Frame vout_frame(double v) {
  const uint32_t raw = uint32_t(v * 1024.0);
  return frame(ID_TELEMETRY, {0x01, 0x75, 0, 0, uint8_t(raw >> 24), uint8_t(raw >> 16), uint8_t(raw >> 8), uint8_t(raw)});
}

// ---------------------------------------------------------------- settings commands
static Frame ack_frame(uint8_t status, uint8_t reg, uint16_t raw) {
  return frame(ID_SET_ACK, {status, reg, 0, 0, 0, 0, uint8_t(raw >> 8), uint8_t(raw & 0xFF)});
}

// polling, telemetry valid at `now`
static void online(Controller &c, uint32_t now) {
  c.set_released(false, now);
  feed_telemetry(c, now);
}

static void test_settings_command_ok() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  online(c, 0);
  uint32_t seq = 0;
  CHECK(c.submit(Setting::OFFLINE_CURRENT, 20.0, 10, &seq) == SubmitResult::ACCEPTED);
  CHECK(seq == 1 && c.command().state == CmdState::QUEUED);
  c.loop(10);
  CHECK(bus.sent.size() == 1 && bus.sent[0].id == ID_SET);
  CHECK(data_is(bus.sent[0], {0x01, 0x04, 0, 0, 0, 0, 0x01, 0x90}));  // 20 A * 20 = 400
  CHECK(c.command().state == CmdState::SENT);
  CHECK(c.submit(Setting::ONLINE_CURRENT, 20.0, 20) == SubmitResult::BUSY);
  c.on_frame(ack_frame(0x01, 0x04, 400), 50);
  CHECK(c.command().state == CmdState::OK && !c.command().late);
  CHECK(c.known(Setting::OFFLINE_CURRENT).known && c.known(Setting::OFFLINE_CURRENT).raw == 400);
  CHECK_NEAR(c.known(Setting::OFFLINE_CURRENT).value, 20.0, 1e-9);
  CHECK(c.known(Setting::OFFLINE_CURRENT).from_this_boot);
  CHECK(c.take_offline_event() && !c.take_offline_event());
  // the paired online write, after the command gap
  CHECK(c.submit(Setting::ONLINE_CURRENT, 20.0, 100) == SubmitResult::RATE_LIMITED);
  CHECK(c.submit(Setting::ONLINE_CURRENT, 20.0, 350) == SubmitResult::ACCEPTED);
  c.loop(350);
  CHECK(bus.sent.back().id == ID_SET && bus.sent.back().data[1] == 0x03);
  c.on_frame(ack_frame(0x01, 0x03, 400), 380);
  CHECK(c.command().state == CmdState::OK && c.known(Setting::ONLINE_CURRENT).known);
  CHECK(!c.take_offline_event());  // online values are not persisted
  // a second identical ACK is stray, changes nothing
  c.on_frame(ack_frame(0x01, 0x03, 400), 390);
  CHECK(c.counters().stray_acks == 1);
  // release forgets the online values (the rectifier drops back to offline), keeps offline
  c.set_released(true, 500);
  CHECK(!c.known(Setting::ONLINE_CURRENT).known && c.known(Setting::OFFLINE_CURRENT).known);
}

static void test_settings_refusals_send_nothing() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  CHECK(c.submit(Setting::OFFLINE_CURRENT, 20.0, 0) == SubmitResult::RELEASED);
  c.set_released(false, 0);
  CHECK(c.submit(Setting::OFFLINE_CURRENT, 20.0, 0) == SubmitResult::CAN_NOT_READY);  // no telemetry
  feed_telemetry(c, 0);
  c.set_bus_off(true);
  CHECK(c.submit(Setting::OFFLINE_CURRENT, 20.0, 0) == SubmitResult::CAN_NOT_READY);
  c.set_bus_off(false);
  EncodeError e = EncodeError::OK;
  CHECK(c.submit(Setting::OFFLINE_VOLTAGE, 48.01, 0, nullptr, &e) == SubmitResult::INVALID_VALUE);
  CHECK(e == EncodeError::ABOVE_HARD_VOLTAGE_LIMIT);
  CHECK(c.submit(Setting::ONLINE_VOLTAGE, 53.5, 0, nullptr, &e) == SubmitResult::INVALID_VALUE);
  CHECK(e == EncodeError::ABOVE_HARD_VOLTAGE_LIMIT);
  CHECK(c.submit(Setting::OFFLINE_VOLTAGE, 47.0, 0, nullptr, &e) == SubmitResult::INVALID_VALUE);
  CHECK(e == EncodeError::BELOW_RANGE);
  CHECK(c.submit(Setting::ONLINE_CURRENT, NAN, 0) == SubmitResult::INVALID_VALUE);
  for (uint32_t t = 0; t < 2000; t += 10)
    c.loop(t);
  CHECK(count_id(bus, ID_SET) == 0);
  CHECK(c.command().seq == 0);
  // telemetry above 48.8 V: the over-voltage correction runs, user commands wait
  c.on_frame(vout_frame(49.5), 2000);
  CHECK(c.ov_state() == OvState::CORRECTING);
  CHECK(c.submit(Setting::OFFLINE_CURRENT, 20.0, 2001) == SubmitResult::BUSY);
}

static void test_settings_timeout_is_unknown_no_retry() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  online(c, 0);
  CHECK(c.submit(Setting::OFFLINE_VOLTAGE, 48.0, 0) == SubmitResult::ACCEPTED);
  c.loop(0);
  CHECK(count_id(bus, ID_SET) == 1);
  for (uint32_t t = 0; t <= 1001; t += 10) {
    feed_telemetry(c, t);
    c.loop(t);
  }
  c.loop(1011);
  CHECK(c.command().state == CmdState::TIMEOUT);
  CHECK(c.unresolved());
  for (uint32_t t = 1011; t < 10000; t += 10) {
    feed_telemetry(c, t);
    c.loop(t);
  }
  CHECK(count_id(bus, ID_SET) == 1);  // never retried
  CHECK(c.submit(Setting::OFFLINE_VOLTAGE, 48.0, 10000) == SubmitResult::UNRESOLVED);
  // a late success ACK resolves it
  c.on_frame(ack_frame(0x01, 0x01, 0xC000), 10001);
  CHECK(c.command().state == CmdState::OK && c.command().late && !c.unresolved());
  CHECK(c.known(Setting::OFFLINE_VOLTAGE).known);

  // explicit clear of an unresolved timeout
  Controller d({1000, 3000}, bus.fn());
  online(d, 0);
  CHECK(d.submit(Setting::ONLINE_CURRENT, 10.0, 0) == SubmitResult::ACCEPTED);
  d.loop(0);
  d.loop(1500);
  CHECK(d.unresolved());
  CHECK(d.clear_unresolved() && !d.unresolved() && !d.clear_unresolved());
  feed_telemetry(d, 2000);
  CHECK(d.submit(Setting::ONLINE_CURRENT, 10.0, 2000) == SubmitResult::ACCEPTED);
}

static void test_settings_rejected_and_mismatch() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  online(c, 0);
  CHECK(c.submit(Setting::OFFLINE_CURRENT, 10.0, 0) == SubmitResult::ACCEPTED);
  c.loop(0);
  c.on_frame(ack_frame(0x21, 0x03, 200), 10);  // other register: stray
  CHECK(c.command().state == CmdState::SENT);
  c.on_frame(ack_frame(0x21, 0x04, 200), 20);  // error
  CHECK(c.command().state == CmdState::REJECTED && !c.unresolved());
  CHECK(!c.known(Setting::OFFLINE_CURRENT).known);
  CHECK(c.submit(Setting::OFFLINE_CURRENT, 10.0, 400) == SubmitResult::ACCEPTED);
  c.loop(400);
  c.on_frame(ack_frame(0x01, 0x04, 201), 420);  // success with another value
  CHECK(c.command().state == CmdState::MISMATCH && c.unresolved());
  CHECK(!c.known(Setting::OFFLINE_CURRENT).known);
}

static void test_settings_not_sent() {
  FakeBus bus;
  bus.accept = false;
  Controller c({1000, 3000}, bus.fn());
  online(c, 0);
  CHECK(c.submit(Setting::OFFLINE_CURRENT, 10.0, 0) == SubmitResult::ACCEPTED);
  for (uint32_t t = 0; t <= 300; t += 10)
    c.loop(t);
  CHECK(c.command().state == CmdState::NOT_SENT && !c.unresolved());
  // released while queued: dropped, never sent later
  FakeBus bus2;
  Controller d({1000, 3000}, bus2.fn());
  online(d, 0);
  d.loop(0);  // poll
  CHECK(d.submit(Setting::OFFLINE_CURRENT, 10.0, 5) == SubmitResult::ACCEPTED);
  d.set_released(true, 6);
  CHECK(d.command().state == CmdState::NOT_SENT);
  d.set_released(false, 100);
  for (uint32_t t = 100; t < 3000; t += 10)
    d.loop(t);
  CHECK(count_id(bus2, ID_SET) == 0);
}

static void test_restore_known() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  c.restore_known(Setting::OFFLINE_VOLTAGE, 0xC000, 48.0);
  CHECK(c.known(Setting::OFFLINE_VOLTAGE).known && !c.known(Setting::OFFLINE_VOLTAGE).from_this_boot);
  CHECK(!c.take_offline_event());
  CHECK(bus.sent.empty());
}

// ---------------------------------------------------------------- reads
static void test_info_elabel_reads() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  online(c, 0);
  c.loop(0);  // poll
  c.loop(10);  // spacing: nothing
  CHECK(bus.sent.size() == 1);
  c.loop(40);
  CHECK(bus.sent.size() == 2 && bus.sent[1].id == ID_INFO_REQ);
  c.loop(80);
  CHECK(bus.sent.size() == 2);  // waits for the answer (retry after 30 s)
  c.on_frame(frame(ID_INFO, {0x00, 0x01, 0x00, 0x00, 0x40, 0x68, 0x0E, 0x27}), 90);
  c.on_frame(frame(ID_INFO, {0x00, 0x02, 0x21, 0x02, 0x03, 0x04, 0x05, 0x06}), 91);
  c.on_frame(frame(ID_INFO, {0x00, 0x03, '2', '1', '0', '2', '3', '1'}), 92);
  c.on_frame(frame(ID_INFO, {0x00, 0x04, '2', '3', '8', '0', 'A', 'B'}), 93);
  c.on_frame(frame(ID_INFO_END, {0x00, 0x05, 0x00, 0x01, 0x00, 0x6E, 0x00, 0x6F}), 94);
  CHECK(c.info().complete && c.info().has_nominal);
  CHECK_NEAR(c.nominal_a(), 52.0, 1e-9);
  CHECK(std::strcmp(c.info().barcode, "2102312380AB") == 0);
  CHECK(c.info().dcdc_version == 0x6E && c.info().pfc_version == 0x6F);
  feed_telemetry(c, 100);
  c.loop(100);
  CHECK(bus.sent.back().id == ID_ELABEL_REQ);
  const char *txt = "BoardType=EN1MRC5S1A\r\nDescription=Rectifier,R4850G2\r\nModel=R4850G2\r\n";
  const size_t n = std::strlen(txt);
  uint16_t part = 1;
  for (size_t off = 0; off < n; off += 6, part++) {
    uint8_t d[8] = {uint8_t(part >> 8), uint8_t(part), 0, 0, 0, 0, 0, 0};
    for (size_t i = 0; i < 6 && off + i < n; i++)
      d[2 + i] = uint8_t(txt[off + i]);
    Frame f = frame(off + 6 >= n ? ID_ELABEL_END : ID_ELABEL, {d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]});
    c.on_frame(f, 110);
  }
  CHECK(c.elabel().complete);
  char v[64];
  CHECK(elabel_value(c.elabel(), "Model", v, sizeof(v)) && std::strcmp(v, "R4850G2") == 0);
  CHECK(elabel_value(c.elabel(), "Description", v, sizeof(v)) && std::strcmp(v, "Rectifier,R4850G2") == 0);
  CHECK(!elabel_value(c.elabel(), "Missing", v, sizeof(v)));
  // no register-get unless requested
  for (uint32_t t = 120; t < 5000; t += 10) {
    feed_telemetry(c, t);
    c.loop(t);
  }
  CHECK(count_id(bus, ID_GET) == 0);
  c.request_probe();
  for (uint32_t t = 5000; t < 6000; t += 10) {
    feed_telemetry(c, t);
    c.loop(t);
  }
  CHECK(count_id(bus, ID_GET) == 4);
  c.on_frame(frame(ID_GET_RESP, {0x01, 0x04, 0, 0, 0, 0, 0x04, 0x6A}), 6000);
  CHECK(c.probes()[3].answered && c.probes()[3].value[5] == 0x6A);
  CHECK(!c.probes()[0].answered);
  // while released: no reads either
  c.set_released(true, 7000);
  const size_t before = bus.sent.size();
  c.request_probe();
  for (uint32_t t = 7000; t < 90000; t += 10)
    c.loop(t);
  CHECK(bus.sent.size() == before);
}

static void test_energy() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  online(c, 0);
  auto set = [&](uint32_t t) {
    feed_telemetry(c, t, 48.0, 10.0, 230.0);
    c.on_frame(frame(ID_TELEMETRY, {0x01, 0x73, 0, 0, 0x00, 0x07, 0x80, 0x00}), t);  // 480 W
    c.on_frame(frame(ID_TELEMETRY_END, {0x01, 0x83, 0, 0, 0, 0, 0, 0}), t);
  };
  for (uint32_t t = 0; t <= 3600000; t += 1000)
    set(t);
  CHECK_NEAR(c.output_ah(), 10.0, 0.01);
  CHECK_NEAR(c.output_wh(), 480.0, 0.5);
  set(3700000);  // gap > 5 s: not integrated
  CHECK_NEAR(c.output_ah(), 10.0, 0.01);
  c.reset_energy();
  CHECK(c.output_ah() == 0.0);
}

// ---------------------------------------------------------------- request body parser
static void test_flat_json() {
  FlatJson j;
  double d = 0;
  CHECK(j.parse("{\"current_a\": 20.5, \"confirm\": true}"));
  CHECK(j.number("current_a", &d) && d == 20.5 && j.is_true("confirm") && j.size() == 2);
  CHECK(!j.number("confirm", &d) && !j.is_true("current_a"));
  CHECK(j.parse(" { } ") && j.size() == 0);
  CHECK(j.parse("{\"voltage_v\":4.8e1}") && j.number("voltage_v", &d) && d == 48.0);
  CHECK(j.parse("{\"confirm\":false}") && !j.is_true("confirm"));
  const char *const allowed[] = {"current_a", "confirm", nullptr};
  CHECK(j.parse("{\"current_a\":1,\"confirm\":true}") && j.only(allowed));
  CHECK(j.parse("{\"voltage_v\":1}") && !j.only(allowed));
  const char *bad[] = {"", "{", "}", "[]", "{\"a\":}", "{\"a\":1,}", "{\"a\":1}x", "{\"a\":\"1\"}",
                       "{\"a\":{\"b\":1}}", "{\"a\":1,\"a\":2}", "{\"A\":1}", "{a:1}", "{\"a\":1.}",
                       "{\"a\":.5}", "{\"a\":1e}", "{\"a\":nan}", "{\"a\":1e999}", "{\"a\":tru}",
                       "{\"a\":1 \"b\":2}", "{\"a\":--1}", "{\"\":1}"};
  for (const char *b : bad)
    CHECK(!j.parse(b));
}

// ---------------------------------------------------------------- start-up hold-off
static Frame bcast(bool ready) { return frame(ID_CURRENT_SAMPLE, {0, 1, 0, uint8_t(ready ? 0 : 1), 0, 0, 0, 0}); }

static ControllerConfig holdoff_cfg() {
  ControllerConfig cfg{};
  cfg.startup_holdoff_ms = 20000;
  return cfg;
}

static void test_startup_holdoff() {
  FakeBus bus;
  Controller c(holdoff_cfg(), bus.fn());
  c.set_released(false, 0);  // latch says polling
  CHECK(c.holdoff_active());
  CHECK(c.state(0) == CanState::HOLDOFF);

  // nothing heard: nothing sent, settings refused
  uint32_t t = 0;
  for (; t < 30000; t += 10)
    c.loop(t);
  CHECK(bus.sent.empty());
  CHECK(c.holdoff_heard_ms(t) == -1);
  CHECK(c.submit(Setting::ONLINE_VOLTAGE, 48.0, t) == SubmitResult::HOLDOFF);
  CHECK(c.submit(Setting::OFFLINE_CURRENT, 10.0, t) == SubmitResult::HOLDOFF);

  // heard for 10 s, then a 3 s gap: the timer restarts
  for (; t < 40000; t += 10) {
    if (t % 400 == 0)
      c.on_frame(bcast(true), t);
    c.loop(t);
  }
  CHECK(bus.sent.empty());
  CHECK(c.holdoff_heard_ms(t) >= 9000);
  for (; t < 43000; t += 10)
    c.loop(t);
  CHECK(c.holdoff_heard_ms(t) == -1);
  CHECK(c.holdoff_active());

  // heard again; a "not ready" broadcast at 53 s restarts it as well
  for (; t < 53000; t += 10) {
    if (t % 400 == 0)
      c.on_frame(bcast(true), t);
    c.loop(t);
  }
  c.on_frame(bcast(false), t);
  CHECK(c.holdoff_heard_ms(t) == -1);
  const uint32_t restart = (t / 400 + 1) * 400;  // next ready broadcast
  for (t += 10; t < restart + 20000 - 10; t += 10) {
    if (t % 400 == 0) {
      c.on_frame(bcast(true), t);
      feed_telemetry(c, t);  // telemetry seen during the hold-off does not make it "online"
    }
    c.loop(t);
  }
  CHECK(bus.sent.empty());
  CHECK(c.holdoff_active());
  CHECK(!c.telemetry_valid(t));
  CHECK(c.state(t) == CanState::HOLDOFF);

  // 20 s heard: the hold-off ends on one pass (no TX), the first poll follows
  for (; t < restart + 20000 + 50; t += 10) {
    if (t % 400 == 0)
      c.on_frame(bcast(true), t);
    c.loop(t);
  }
  CHECK(!c.holdoff_active());
  CHECK(count_id(bus, ID_POLL) == 1);
  CHECK(!bus.sent.empty() && bus.sent[0].id == ID_POLL);  // the poll is the first frame sent
  CHECK(c.state(t) != CanState::HOLDOFF);

  // rectifier answers: online, polls continue
  for (; t < restart + 40000; t += 10) {
    if (t % 400 == 0) {
      c.on_frame(bcast(true), t);
      feed_telemetry(c, t);
    }
    c.loop(t);
  }
  CHECK(c.state(t) == CanState::ONLINE);
  const size_t polls = count_id(bus, ID_POLL);
  CHECK(polls >= 19);

  // rectifier goes silent: after 10 s the hold-off applies again and every TX stops
  const uint32_t silent_from = t;
  for (; t < silent_from + 10500; t += 10)
    c.loop(t);
  CHECK(c.holdoff_active());
  CHECK(c.state(t) == CanState::HOLDOFF);
  const size_t sent_at_rearm = bus.sent.size();
  CHECK(sent_at_rearm <= polls + 11);
  for (; t < silent_from + 60000; t += 10)
    c.loop(t);
  CHECK(bus.sent.size() == sent_at_rearm);
  for (const auto &f : bus.sent)
    CHECK(f.id != ID_SET);  // the hold-off never sends a setting
}

static void test_startup_holdoff_tracked_while_released() {
  FakeBus bus;
  Controller c(holdoff_cfg(), bus.fn());
  CHECK(c.released());
  uint32_t t = 0;
  for (; t < 25000; t += 10) {
    if (t % 400 == 0)
      c.on_frame(bcast(true), t);
    c.loop(t);
  }
  CHECK(bus.sent.empty());
  CHECK(!c.holdoff_active());  // tracked while released
  CHECK(c.state(t) == CanState::RELEASED);
  c.set_released(false, t);
  c.loop(t);
  CHECK(count_id(bus, ID_POLL) == 1);  // rearm after the hold-off polls right away
}

static void test_holdoff_disabled_by_default() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  CHECK(!c.holdoff_active());
  c.set_released(false, 0);
  c.loop(0);
  CHECK(count_id(bus, ID_POLL) == 1);
}

void test_host_allowed() {
  using r4850::host_allowed;
  CHECK(host_allowed(""));
  CHECK(host_allowed("192.168.1.10"));
  CHECK(host_allowed("192.168.1.10:80"));
  CHECK(host_allowed("[fe80::1]:80"));
  CHECK(host_allowed("huawei-gateway.local"));
  CHECK(host_allowed("Huawei-Gateway.LOCAL."));
  CHECK(host_allowed("huawei-gateway.local:80"));
  CHECK(host_allowed("huawei-gateway"));
  CHECK(!host_allowed("evil.example.com"));
  CHECK(!host_allowed("evil.example.com:80"));
  CHECK(!host_allowed("x.local.example.com"));
  CHECK(!host_allowed(":80"));
}

// ---------------------------------------------------------------- power off / on (01 31)
static size_t count_power(const FakeBus &bus) {
  size_t n = 0;
  for (const auto &f : bus.sent)
    n += f.id == ID_SET && f.data[1] == 0x31;
  return n;
}

static void test_power_frames() {
  const Frame off = make_power_request(true), clr = make_power_request(false);
  CHECK(off.id == ID_SET && off.extended && off.len == 8);
  CHECK(data_is(off, {0x01, 0x31, 0x00, 0x01, 0, 0, 0, 0}));
  CHECK(data_is(clr, {0x01, 0x31, 0x00, 0x00, 0, 0, 0, 0}));
  CHECK(control_ack_ok(frame(ID_SET_ACK, {0x01, 0x31, 0x00, 0x01, 0, 0, 0, 0}), off));
  CHECK(!control_ack_ok(frame(ID_SET_ACK, {0x01, 0x31, 0x00, 0x00, 0, 0, 0, 0}), off));
  CHECK(control_ack_ok(frame(ID_SET_ACK, {0x01, 0x31, 0x00, 0x00, 0, 0, 0, 0}), clr));
  CHECK(!control_ack_ok(frame(ID_SET_ACK, {0x21, 0x31, 0x00, 0x00, 0, 0, 0, 0}), clr));
  CHECK(!control_ack_ok(frame(ID_SET_ACK, {0x01, 0x32, 0x00, 0x01, 0, 0, 0, 0}), off));  // standby ACK
}

static void test_power_commands() {
  {  // clear (00) acknowledged, then shutdown (01) acknowledged; nothing else is written
    FakeBus bus;
    ControllerConfig cfg{1000, 3000};
    cfg.command_gap_ms = 0;
    Controller c(cfg, bus.fn());
    online(c, 0);
    c.loop(0);
    uint32_t seq = 0;
    CHECK(c.submit_power(false, 10, &seq) == SubmitResult::ACCEPTED && seq != 0);
    CHECK(c.submit_power(true, 10) == SubmitResult::BUSY);
    c.loop(40);
    CHECK(data_is(bus.sent.back(), {0x01, 0x31, 0x00, 0x00, 0, 0, 0, 0}));
    CHECK(c.command().kind == CmdKind::POWER && c.command().raw == 0);
    c.on_frame(frame(ID_SET_ACK, {0x01, 0x32, 0x00, 0x00, 0, 0, 0, 0}), 50);  // other register: stray
    CHECK(c.command().state == CmdState::SENT);
    c.on_frame(frame(ID_SET_ACK, {0x01, 0x31, 0x00, 0x00, 0, 0, 0, 0}), 60);
    CHECK(c.command().state == CmdState::OK);
    CHECK(c.submit_power(true, 70) == SubmitResult::ACCEPTED);
    c.loop(100);
    CHECK(data_is(bus.sent.back(), {0x01, 0x31, 0x00, 0x01, 0, 0, 0, 0}));
    c.on_frame(frame(ID_SET_ACK, {0x01, 0x31, 0x00, 0x01, 0, 0, 0, 0}), 120);
    CHECK(c.command().state == CmdState::OK && c.command().raw == 1);
    CHECK(count_power(bus) == 2);
    for (Setting st : ALL_SETTINGS)
      CHECK(!c.known(st).known);
    for (const auto &f : bus.sent)
      CHECK(f.id == ID_POLL || (f.id == ID_SET && f.data[1] == 0x31));
  }
  {  // no ACK: timeout, unknown outcome, never retried
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    online(c, 0);
    c.loop(0);
    CHECK(c.submit_power(true, 10) == SubmitResult::ACCEPTED);
    for (uint32_t t = 40; t < 20000; t += 10) {
      if (t % 1000 == 0)
        feed_telemetry(c, t);
      c.loop(t);
    }
    CHECK(c.command().state == CmdState::TIMEOUT && c.unresolved());
    CHECK(count_power(bus) == 1);
    CHECK(c.submit_power(false, 20000) == SubmitResult::UNRESOLVED);
  }
  {  // a trip while queued: never sent
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    online(c, 0);
    c.loop(0);
    CHECK(c.submit_power(true, 10) == SubmitResult::ACCEPTED);
    c.set_released(true, 11);
    for (uint32_t t = 11; t < 3000; t += 10)
      c.loop(t);
    CHECK(count_power(bus) == 0 && c.command().state == CmdState::NOT_SENT);
  }
  {  // unsupported: refused by the rectifier
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    online(c, 0);
    c.loop(0);
    CHECK(c.submit_power(false, 10) == SubmitResult::ACCEPTED);
    c.loop(40);
    c.on_frame(frame(ID_SET_ACK, {0x23, 0x31, 0x00, 0x00, 0, 0, 0, 0}), 60);
    CHECK(c.command().state == CmdState::REJECTED && c.command().ack_status == 0x23);
  }
  {  // released / no telemetry / hold-off: refused, nothing sent
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    CHECK(c.submit_power(true, 0) == SubmitResult::RELEASED);
    c.set_released(false, 0);
    CHECK(c.submit_power(true, 0) == SubmitResult::CAN_NOT_READY);
    FakeBus bus2;
    Controller h(holdoff_cfg(), bus2.fn());
    h.set_released(false, 0);
    CHECK(h.submit_power(false, 0) == SubmitResult::HOLDOFF);
    CHECK(count_power(bus) == 0 && bus2.sent.empty());
  }
}

// The rectifier reports "not ready" while its output is off, so the hold-off never ends by
// itself; end_holdoff() starts polling at once.
static void test_end_holdoff() {
  FakeBus bus;
  Controller c(holdoff_cfg(), bus.fn());
  c.set_released(false, 0);
  uint32_t t = 0;
  for (; t < 30000; t += 10) {
    if (t % 400 == 0)
      c.on_frame(bcast(false), t);
    c.loop(t);
  }
  CHECK(c.holdoff_active());
  CHECK(bus.sent.empty());
  CHECK(c.end_holdoff(t));
  CHECK(!c.end_holdoff(t));
  CHECK(!c.holdoff_active());
  c.loop(t);
  CHECK(bus.sent.size() == 1 && bus.sent[0].id == ID_POLL);
  CHECK(c.state(t) == CanState::STARTING);
}

// ---------------------------------------------------------------- over-voltage protection
static const uint16_t RAW_48V = 0xC000;  // 48.0 V x 1024
static const std::initializer_list<uint8_t> ONLINE_48 = {0x01, 0x00, 0, 0, 0, 0, 0xC0, 0x00};
static const std::initializer_list<uint8_t> OFFLINE_48 = {0x01, 0x01, 0, 0, 0, 0, 0xC0, 0x00};
static const std::initializer_list<uint8_t> POWER_OFF = {0x01, 0x31, 0x00, 0x01, 0, 0, 0, 0};

static void run_until(Controller &c, uint32_t from, uint32_t to) {
  for (uint32_t t = from; t < to; t += 10)
    c.loop(t);
}
static size_t count_data(const FakeBus &bus, std::initializer_list<uint8_t> d) {
  size_t n = 0;
  for (const auto &f : bus.sent)
    n += f.id == ID_SET && data_is(f, d);
  return n;
}
// polling, a reading of `v` at t=100, and the first correction frame on the bus
static void start_ov(Controller &c, double v = 53.5) {
  online(c, 0);
  c.loop(0);  // poll
  c.on_frame(vout_frame(v), 100);
  c.loop(100);
}

// Online 48.0 V first, then offline 48.0 V, then the output reads <= 48.5 V.
static void test_ov_correct_ok() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  start_ov(c);
  CHECK(c.ov_state() == OvState::CORRECTING && c.take_ov_event() && !c.take_ov_event());
  CHECK(!c.released());
  CHECK(data_is(bus.sent.back(), ONLINE_48));
  CHECK(c.submit(Setting::OFFLINE_CURRENT, 10.0, 100) == SubmitResult::BUSY);  // user writes wait
  c.on_frame(ack_frame(0x01, 0x00, RAW_48V), 120);
  c.loop(140);
  CHECK(data_is(bus.sent.back(), OFFLINE_48));  // at once, no command gap
  c.on_frame(vout_frame(48.6), 150);            // falling, still above the verify limit
  c.on_frame(ack_frame(0x01, 0x01, RAW_48V), 160);
  c.loop(170);
  CHECK(c.ov_state() == OvState::CORRECTING);
  run_until(c, 180, 400);
  CHECK(count_id(bus, ID_POLL) >= 2);  // polled every 250 ms while correcting
  c.on_frame(vout_frame(48.12), 400);
  CHECK(c.ov_state() == OvState::CORRECTED && c.take_ov_event());
  CHECK(c.known(Setting::OFFLINE_VOLTAGE).known && c.known(Setting::OFFLINE_VOLTAGE).raw == RAW_48V);
  CHECK(c.take_offline_event());
  CHECK(c.counters().overvoltage_corrections == 1 && c.counters().overvoltage_shutdowns == 0);
  CHECK(count_id(bus, ID_SET) == 2);
  // a second over-voltage this boot: power off at once, no second correction
  c.on_frame(vout_frame(50.0), 10000);
  CHECK(c.ov_state() == OvState::SHUTTING_DOWN);
  c.loop(10000);
  CHECK(data_is(bus.sent.back(), POWER_OFF));
  c.on_frame(frame(ID_SET_ACK, POWER_OFF), 10020);
  c.loop(10030);
  CHECK(c.ov_state() == OvState::SHUT_DOWN);
  c.on_frame(vout_frame(3.0), 11000);  // the output fell
  run_until(c, 11000, 20000);
  CHECK(c.ov_state() == OvState::SHUT_DOWN && !c.released());  // keeps polling
  CHECK(count_data(bus, ONLINE_48) == 1 && count_data(bus, OFFLINE_48) == 1 && count_data(bus, POWER_OFF) == 1);
}

// A reading <= 48.5 V between the two ACKs counts: corrected on the offline ACK.
static void test_ov_correct_low_before_offline_ack() {
  FakeBus bus;
  Controller c({1000, 3000}, bus.fn());
  start_ov(c);
  c.on_frame(ack_frame(0x01, 0x00, RAW_48V), 120);
  c.loop(140);
  c.on_frame(vout_frame(48.1), 150);
  c.on_frame(ack_frame(0x01, 0x01, RAW_48V), 160);
  c.loop(170);
  CHECK(c.ov_state() == OvState::CORRECTED);
}

static void ack_off(Controller &c, uint32_t t) { c.on_frame(frame(ID_SET_ACK, POWER_OFF), t); }

static void test_ov_shutdown_paths() {
  {  // online write refused: power off, offline never sent
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    start_ov(c);
    c.on_frame(ack_frame(0x21, 0x00, RAW_48V), 120);
    c.loop(140);
    CHECK(c.ov_state() == OvState::SHUTTING_DOWN && data_is(bus.sent.back(), POWER_OFF));
    CHECK(count_data(bus, OFFLINE_48) == 0);
    ack_off(c, 160);
    c.loop(170);
    CHECK(c.ov_state() == OvState::SHUT_DOWN && c.counters().overvoltage_shutdowns == 1);
  }
  {  // no ACK for the online write: timeout, then power off
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    start_ov(c);
    run_until(c, 110, 1200);
    CHECK(c.ov_state() == OvState::SHUTTING_DOWN && data_is(bus.sent.back(), POWER_OFF));
    CHECK(count_data(bus, ONLINE_48) == 1 && count_data(bus, OFFLINE_48) == 0);
  }
  {  // offline write refused after online was acknowledged: power off
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    start_ov(c);
    c.on_frame(ack_frame(0x01, 0x00, RAW_48V), 120);
    c.loop(140);
    c.on_frame(vout_frame(48.1), 150);
    c.on_frame(ack_frame(0x21, 0x01, RAW_48V), 160);
    c.loop(170);
    CHECK(c.ov_state() == OvState::SHUTTING_DOWN && data_is(bus.sent.back(), POWER_OFF));
  }
  {  // both acknowledged, but the output stays high: power off after 3 s
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    start_ov(c);
    c.on_frame(ack_frame(0x01, 0x00, RAW_48V), 120);
    c.loop(140);
    c.on_frame(ack_frame(0x01, 0x01, RAW_48V), 160);
    for (uint32_t t = 170; t < 3100; t += 10) {
      if (t % 250 == 0)
        c.on_frame(vout_frame(53.4), t);
      c.loop(t);
    }
    CHECK(c.ov_state() == OvState::CORRECTING);  // window: 3 s from the detection at 100
    run_until(c, 3100, 3200);
    CHECK(c.ov_state() == OvState::SHUTTING_DOWN && data_is(bus.sent.back(), POWER_OFF));
  }
  {  // power off never acknowledged: sent twice, then silent for the rest of the boot
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    start_ov(c);
    c.on_frame(ack_frame(0x21, 0x00, RAW_48V), 120);
    run_until(c, 130, 5000);
    CHECK(count_data(bus, POWER_OFF) == 2);
    CHECK(c.ov_state() == OvState::FAILED && c.released());
    CHECK(!c.set_released(false, 5000));  // no way back to polling until reboot
    const size_t n = bus.sent.size();
    run_until(c, 5000, 60000);
    CHECK(bus.sent.size() == n);
    CHECK(c.state(60000) == CanState::RELEASED);
  }
  {  // power off acknowledged but the output does not fall: silent after 5 s
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    start_ov(c);
    c.on_frame(ack_frame(0x21, 0x00, RAW_48V), 120);
    c.loop(140);
    ack_off(c, 160);
    for (uint32_t t = 170; t < 5400; t += 10) {
      if (t % 1000 == 0)
        c.on_frame(vout_frame(53.4), t);
      c.loop(t);
    }
    CHECK(c.ov_state() == OvState::FAILED && c.released());
    CHECK(count_data(bus, POWER_OFF) == 1);
  }
  {  // switched back on after a shutdown, over again: power off again
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    start_ov(c);
    c.on_frame(ack_frame(0x21, 0x00, RAW_48V), 120);
    c.loop(140);
    ack_off(c, 160);
    c.loop(170);
    c.on_frame(vout_frame(0.4), 1000);
    c.on_frame(vout_frame(53.5), 20000);
    CHECK(c.ov_state() == OvState::SHUTTING_DOWN);
    c.loop(20000);
    CHECK(count_data(bus, POWER_OFF) == 2);
  }
  {  // a queued user command is dropped, never sent
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    online(c, 0);
    c.loop(0);
    CHECK(c.submit(Setting::OFFLINE_CURRENT, 10.0, 50) == SubmitResult::ACCEPTED);
    c.on_frame(vout_frame(53.5), 60);
    CHECK(c.command().state == CmdState::NOT_SENT);
    c.loop(100);
    CHECK(data_is(bus.sent.back(), ONLINE_48));
    for (const auto &f : bus.sent)
      CHECK(!(f.id == ID_SET && f.data[1] == 0x04));
  }
  {  // seen during the hold-off (another controller polling): power off, never a setting
    FakeBus bus;
    Controller c(holdoff_cfg(), bus.fn());
    c.set_released(false, 0);
    c.on_frame(vout_frame(53.5), 10);
    CHECK(c.ov_state() == OvState::SHUTTING_DOWN && !c.holdoff_active());
    c.loop(20);
    CHECK(bus.sent.size() == 1 && data_is(bus.sent[0], POWER_OFF));
  }
  {  // rectifier silent during the correction: silent
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    ControllerConfig cfg{1000, 3000};
    cfg.startup_holdoff_ms = 20000;
    Controller h(cfg, bus.fn());
    h.set_released(false, 0);
    uint32_t t = 0;
    for (; t < 22000; t += 10) {
      if (t % 400 == 0)
        h.on_frame(bcast(true), t);
      h.loop(t);
    }
    feed_telemetry(h, t);
    h.on_frame(vout_frame(53.5), t);
    CHECK(h.ov_state() == OvState::CORRECTING);
    run_until(h, t, t + 15000);  // nothing heard
    CHECK(h.ov_state() == OvState::FAILED && h.released());
    (void) c;
  }
  {  // at the threshold: nothing happens
    FakeBus bus;
    Controller c({1000, 3000}, bus.fn());
    online(c, 0);
    c.on_frame(vout_frame(48.8), 10);
    CHECK(c.ov_state() == OvState::IDLE);
  }
}

int main() {
  test_hard_voltage_cap();
  test_poll_vector();
  test_setpoint_vectors();
  test_setpoint_rounding_and_errors();
  test_telemetry_vector();
  test_telemetry_fields();
  test_invalid_frames();
  test_acks();
  test_current_sample();
  test_released_by_default_sends_nothing();
  test_polling_interval();
  test_poll_failure_counted();
  test_release_stops_tx_immediately_and_rearm();
  test_staleness();
  test_bus_off_state();
  test_time_wrap();
  test_counters_and_ids();
  test_info_and_elabel_decode();
  test_settings_command_ok();
  test_settings_refusals_send_nothing();
  test_settings_timeout_is_unknown_no_retry();
  test_settings_rejected_and_mismatch();
  test_settings_not_sent();
  test_restore_known();
  test_info_elabel_reads();
  test_energy();
  test_flat_json();
  test_host_allowed();
  test_ov_correct_ok();
  test_ov_correct_low_before_offline_ack();
  test_ov_shutdown_paths();
  test_startup_holdoff();
  test_startup_holdoff_tracked_while_released();
  test_holdoff_disabled_by_default();
  test_power_frames();
  test_power_commands();
  test_end_holdoff();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
