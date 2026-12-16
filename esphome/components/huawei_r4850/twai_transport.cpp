#ifdef USE_ESP32

#include "twai_transport.h"

#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::huawei_r4850 {

static const char *const TAG = "huawei_r4850.twai";
static constexpr UBaseType_t RX_QUEUE_LEN = 128;
static constexpr uint32_t TX_STUCK_MS = 500;        // a frame in flight this long is abandoned
static constexpr uint32_t BACKOFF_MAX_MS = 30000;

const char *twai_mode_str(TwaiMode m) {
  switch (m) {
    case TwaiMode::NORMAL: return "normal";
    case TwaiMode::LISTEN_ONLY: return "listen_only";
    default: return "off";
  }
}

static const char *error_state_str(uint8_t s) {
  switch (s) {
    case TWAI_ERROR_ACTIVE: return "active";
    case TWAI_ERROR_WARNING: return "warning";
    case TWAI_ERROR_PASSIVE: return "passive";
    case TWAI_ERROR_BUS_OFF: return "bus_off";
    default: return "unknown";
  }
}

// ---------------------------------------------------------------- ISR callbacks
bool TwaiTransport::on_rx_done_(twai_node_handle_t handle, const twai_rx_done_event_data_t *, void *ctx) {
  auto *self = static_cast<TwaiTransport *>(ctx);
  uint8_t buf[64];  // room for an FD frame so the driver never truncates; FD is rejected later
  twai_frame_t rx{};
  rx.buffer = buf;
  rx.buffer_len = sizeof(buf);
  if (twai_node_receive_from_isr(handle, &rx) != ESP_OK)
    return false;
  RxItem item{};
  item.id = rx.header.id;
  item.flags = uint8_t((rx.header.ide ? 1 : 0) | (rx.header.rtr ? 2 : 0) | (rx.header.fdf ? 4 : 0));
  const uint16_t len = rx.header.fdf ? twaifd_dlc2len(rx.header.dlc) : (rx.header.dlc > 8 ? 8 : rx.header.dlc);
  item.len = uint8_t(len > 8 ? 9 : len);  // 9 marks "more than 8" (invalid for this protocol)
  std::memcpy(item.data, buf, len > 8 ? 8 : len);
  BaseType_t woken = pdFALSE;
  if (xQueueSendFromISR(self->rx_queue_, &item, &woken) != pdTRUE)
    self->rx_dropped_.fetch_add(1, std::memory_order_relaxed);
  return woken == pdTRUE;
}

bool TwaiTransport::on_tx_done_(twai_node_handle_t, const twai_tx_done_event_data_t *edata, void *ctx) {
  auto *self = static_cast<TwaiTransport *>(ctx);
  if (!edata->is_tx_success)
    self->tx_failed_.fetch_add(1, std::memory_order_relaxed);
  self->tx_in_flight_.store(false, std::memory_order_release);
  return false;
}

bool TwaiTransport::on_state_change_(twai_node_handle_t, const twai_state_change_event_data_t *edata, void *ctx) {
  static_cast<TwaiTransport *>(ctx)->error_state_.store(uint8_t(edata->new_sta), std::memory_order_relaxed);
  return false;
}

bool TwaiTransport::on_error_(twai_node_handle_t, const twai_error_event_data_t *, void *ctx) {
  static_cast<TwaiTransport *>(ctx)->bus_errors_.fetch_add(1, std::memory_order_relaxed);
  return false;
}

// ---------------------------------------------------------------- node lifecycle
void TwaiTransport::close_() {
  if (node_ != nullptr) {
    twai_node_disable(node_);
    twai_node_delete(node_);
    node_ = nullptr;
  }
  tx_in_flight_.store(false);
  error_state_.store(TWAI_ERROR_ACTIVE);
  recovering_ = false;
  bus_off_since_ = 0;
  backoff_ms_ = 1000;
  tec_ = rec_ = 0;
  mode_ = TwaiMode::OFF;
}

bool TwaiTransport::set_mode(TwaiMode mode) {
  if (mode == mode_ && (mode == TwaiMode::OFF || node_ != nullptr))
    return true;
  if (rx_queue_ == nullptr) {
    rx_queue_ = xQueueCreate(RX_QUEUE_LEN, sizeof(RxItem));
    if (rx_queue_ == nullptr) {
      ESP_LOGE(TAG, "RX queue allocation failed");
      return false;
    }
  }
  close_();
  if (mode == TwaiMode::OFF)
    return true;

  twai_onchip_node_config_t cfg{};
  cfg.io_cfg.tx = gpio_num_t(tx_pin_);
  cfg.io_cfg.rx = gpio_num_t(rx_pin_);
  cfg.io_cfg.quanta_clk_out = GPIO_NUM_NC;
  cfg.io_cfg.bus_off_indicator = GPIO_NUM_NC;
  cfg.bit_timing.bitrate = bitrate_;
  cfg.fail_retry_cnt = 3;  // never "retransmit forever": a lost poll is simply counted
  cfg.tx_queue_depth = 2;
  cfg.flags.enable_listen_only = (mode == TwaiMode::LISTEN_ONLY) ? 1 : 0;
  cfg.flags.no_receive_rtr = 0;  // receive them so they are counted as invalid

  esp_err_t err = twai_new_node_onchip(&cfg, &node_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "twai_new_node_onchip (%s) failed: %s", twai_mode_str(mode), esp_err_to_name(err));
    node_ = nullptr;
    return false;
  }
  twai_event_callbacks_t cbs{};
  cbs.on_rx_done = &TwaiTransport::on_rx_done_;
  cbs.on_tx_done = &TwaiTransport::on_tx_done_;
  cbs.on_state_change = &TwaiTransport::on_state_change_;
  cbs.on_error = &TwaiTransport::on_error_;
  err = twai_node_register_event_callbacks(node_, &cbs, this);
  if (err == ESP_OK)
    err = twai_node_enable(node_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "TWAI node setup failed: %s", esp_err_to_name(err));
    twai_node_delete(node_);
    node_ = nullptr;
    return false;
  }
  mode_ = mode;
  restarts_++;
  ESP_LOGI(TAG, "TWAI node %s: TX GPIO%d, RX GPIO%d, %" PRIu32 " bit/s, classic frames", twai_mode_str(mode),
           tx_pin_, rx_pin_, bitrate_);
  return true;
}

// ---------------------------------------------------------------- data path
bool TwaiTransport::send(const ::r4850::proto::Frame &f) {
  if (mode_ != TwaiMode::NORMAL || node_ == nullptr)
    return false;
  if (error_state_.load(std::memory_order_relaxed) == TWAI_ERROR_BUS_OFF)
    return false;
  if (tx_in_flight_.load(std::memory_order_acquire))
    return false;  // previous frame not finished: report, don't queue up behind it
  if (f.len > 8)
    return false;
  std::memcpy(tx_buf_, f.data, f.len);
  tx_frame_ = twai_frame_t{};
  tx_frame_.header.id = f.id;
  tx_frame_.header.dlc = f.len;
  tx_frame_.header.ide = f.extended ? 1 : 0;
  tx_frame_.header.rtr = 0;
  tx_frame_.header.fdf = 0;
  tx_frame_.header.brs = 0;
  tx_frame_.buffer = tx_buf_;
  tx_frame_.buffer_len = f.len;
  tx_in_flight_.store(true, std::memory_order_release);
  tx_started_at_ = millis();
  if (twai_node_transmit(node_, &tx_frame_, 0) != ESP_OK) {
    tx_in_flight_.store(false, std::memory_order_release);
    return false;
  }
  return true;
}

bool TwaiTransport::receive(::r4850::proto::Frame *out) {
  if (rx_queue_ == nullptr)
    return false;
  RxItem item;
  if (xQueueReceive(rx_queue_, &item, 0) != pdTRUE)
    return false;
  out->id = item.id;
  out->extended = (item.flags & 1) != 0;
  out->rtr = (item.flags & 2) != 0;
  // an FD frame is never valid for this protocol: give it an impossible length
  out->len = (item.flags & 4) ? 9 : item.len;
  std::memcpy(out->data, item.data, sizeof(out->data));
  return true;
}

void TwaiTransport::loop(uint32_t now) {
  if (node_ == nullptr)
    return;
  twai_node_status_t st{};
  if (twai_node_get_info(node_, &st, nullptr) == ESP_OK) {
    tec_ = st.tx_error_count;
    rec_ = st.rx_error_count;
    error_state_.store(uint8_t(st.state), std::memory_order_relaxed);
  }
  // A frame that never completes (e.g. no ACK and retries pending) must not block polling
  // forever; the driver's retry limit normally ends it long before this.
  if (tx_in_flight_.load() && now - tx_started_at_ > TX_STUCK_MS) {
    ESP_LOGW(TAG, "TX did not complete within %" PRIu32 " ms", TX_STUCK_MS);
    tx_failed_.fetch_add(1);
    const TwaiMode m = mode_;
    close_();     // drop the stuck frame by recreating the node
    set_mode(m);
    return;
  }
  const bool bus_off = error_state_.load() == TWAI_ERROR_BUS_OFF;
  if (!bus_off) {
    if (recovering_) {
      ESP_LOGI(TAG, "Bus-off recovered");
      recovering_ = false;
    }
    if (bus_off_since_ != 0 && now - bus_off_since_ > 60000)
      backoff_ms_ = 1000;  // stable again: reset the backoff
    return;
  }
  if (mode_ != TwaiMode::NORMAL)
    return;
  if (bus_off_since_ == 0) {
    bus_off_since_ = now ? now : 1;
    next_recovery_at_ = now + backoff_ms_;
    ESP_LOGW(TAG, "Bus-off (TEC %u): recovery in %" PRIu32 " ms", tec_, backoff_ms_);
    return;
  }
  if (int32_t(now - next_recovery_at_) >= 0 && !recovering_) {
    if (twai_node_recover(node_) == ESP_OK) {
      recovering_ = true;
      recoveries_++;
      ESP_LOGW(TAG, "Bus-off recovery started (#%" PRIu32 ")", recoveries_);
    }
    backoff_ms_ = backoff_ms_ * 2 > BACKOFF_MAX_MS ? BACKOFF_MAX_MS : backoff_ms_ * 2;
    next_recovery_at_ = now + backoff_ms_;
    bus_off_since_ = now ? now : 1;
  }
}

TwaiStats TwaiTransport::stats() const {
  TwaiStats s;
  s.error_state = node_ == nullptr ? "off" : error_state_str(error_state_.load());
  s.bus_off = node_ != nullptr && error_state_.load() == TWAI_ERROR_BUS_OFF;
  s.tec = tec_;
  s.rec = rec_;
  s.bus_errors = bus_errors_.load();
  s.rx_dropped = rx_dropped_.load();
  s.tx_failed = tx_failed_.load();
  s.recoveries = recoveries_;
  s.restarts = restarts_;
  return s;
}

}  // namespace esphome::huawei_r4850

#endif  // USE_ESP32
