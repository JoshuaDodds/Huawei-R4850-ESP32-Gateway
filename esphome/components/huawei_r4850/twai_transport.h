// CAN transport on the ESP32-C5 on-chip TWAI controller, ESP-IDF 6.x node API (esp_twai.h).
//
// Why not ESPHome's esp32_can: it uses the legacy driver (driver/twai.h), which ESP-IDF 6.1 does
// not build for TWAI-FD capable chips such as the ESP32-C5 (link fails).
//
// Modes:
//   NORMAL       transmit and acknowledge (needed to poll)
//   LISTEN_ONLY  no transmissions and no acknowledgements at all: used while released, so the
//                gateway is electrically passive but still sees what the rectifier broadcasts
//   OFF          node deleted
//
// Classic frames only: TX frames never set FDF/BRS; received FD frames are flagged and rejected.
// RX: the ISR copies frames into a bounded FreeRTOS queue (no parsing, allocation or logging
// in the ISR); the main loop drains it.
// TX: one frame in flight at a time from a static buffer that outlives the asynchronous send.
#pragma once

#ifdef USE_ESP32

#include <atomic>
#include <cstdint>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "esp_twai.h"
#include "esp_twai_onchip.h"

#include "protocol.h"

namespace esphome::huawei_r4850 {

enum class TwaiMode : uint8_t { OFF, NORMAL, LISTEN_ONLY };
const char *twai_mode_str(TwaiMode m);

struct RxItem {
  uint32_t id;
  uint8_t flags;  // bit0 extended, bit1 rtr, bit2 fd
  uint8_t len;
  uint8_t data[8];
};

struct TwaiStats {
  const char *error_state{"off"};  // active / warning / passive / bus_off / off
  bool bus_off{false};
  uint16_t tec{0};
  uint16_t rec{0};
  uint32_t bus_errors{0};          // error events since boot (all nodes created)
  uint32_t rx_dropped{0};          // RX queue full
  uint32_t tx_failed{0};           // frames given up after the hardware retries
  uint32_t recoveries{0};          // bus-off recoveries started
  uint32_t restarts{0};            // node (re)creations
};

class TwaiTransport {
 public:
  void configure(int tx_pin, int rx_pin, uint32_t bitrate) {
    tx_pin_ = tx_pin;
    rx_pin_ = rx_pin;
    bitrate_ = bitrate;
  }
  // (Re)create the node in the given mode. Returns false on a driver error.
  bool set_mode(TwaiMode mode);
  TwaiMode mode() const { return mode_; }

  // Queue one classic frame. False if not in NORMAL mode, bus-off, a frame is still in flight,
  // or the driver refuses it.
  bool send(const ::r4850::proto::Frame &f);
  // Pop one received frame (main loop). False when the queue is empty.
  bool receive(::r4850::proto::Frame *out);

  // Call from the main loop: bus-off recovery with bounded backoff, stats refresh.
  void loop(uint32_t now);
  TwaiStats stats() const;

 protected:
  static bool on_rx_done_(twai_node_handle_t handle, const twai_rx_done_event_data_t *edata, void *ctx);
  static bool on_tx_done_(twai_node_handle_t handle, const twai_tx_done_event_data_t *edata, void *ctx);
  static bool on_state_change_(twai_node_handle_t handle, const twai_state_change_event_data_t *edata, void *ctx);
  static bool on_error_(twai_node_handle_t handle, const twai_error_event_data_t *edata, void *ctx);
  void close_();

  int tx_pin_{-1};
  int rx_pin_{-1};
  uint32_t bitrate_{125000};
  TwaiMode mode_{TwaiMode::OFF};
  twai_node_handle_t node_{nullptr};
  QueueHandle_t rx_queue_{nullptr};

  // TX buffer: valid until on_tx_done
  twai_frame_t tx_frame_{};
  uint8_t tx_buf_[8]{};
  std::atomic<bool> tx_in_flight_{false};
  uint32_t tx_started_at_{0};

  std::atomic<uint8_t> error_state_{TWAI_ERROR_ACTIVE};
  std::atomic<uint32_t> bus_errors_{0};
  std::atomic<uint32_t> rx_dropped_{0};
  std::atomic<uint32_t> tx_failed_{0};
  uint32_t recoveries_{0};
  uint32_t restarts_{0};

  // bus-off recovery backoff
  uint32_t bus_off_since_{0};
  uint32_t next_recovery_at_{0};
  uint32_t backoff_ms_{1000};
  bool recovering_{false};

  // cached counters (refreshed in loop)
  uint16_t tec_{0};
  uint16_t rec_{0};
};

}  // namespace esphome::huawei_r4850

#endif  // USE_ESP32
