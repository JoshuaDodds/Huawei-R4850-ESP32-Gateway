# Huawei R4850G2 CAN protocol (as implemented)

This page describes the subset of the Huawei R4850G2 CAN protocol that the gateway implements.
Sources: Craig Peacock's GPL-3.0 [r4850.c](https://github.com/craigpeacock/Huawei_R4850G2_CAN)
([fork](https://github.com/JoshuaDodds/Huawei_R4850G2_CAN)), the MIT-licensed
[patagonaa/huawei-r48xx](https://github.com/patagonaa/huawei-r48xx) protocol notes, and the
[beyondlogic review](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/).
"Measured" refers to observations on the reference unit (see [Commissioning](COMMISSIONING.md)).
The implementation is in `esphome/components/huawei_r4850/protocol.h`, with tests in
`tests/test_main.cpp`.

## Bus

Classical CAN 2.0B at 125 kbit/s, 29-bit extended IDs, DLC 8. Frames that are not extended,
are RTR, or have a DLC other than 8 are counted as invalid and ignored. The ESP32-C5's TWAI
controller is driven through the ESP-IDF 6.1 node API (`twai_transport.*`). It is listen-only
during the start-up hold-off and when silent (after a failed over-voltage power off), and in
normal mode while polling, with at most 3 hardware retries per frame.

ID layout (patagonaa): bits 28–23 protocol (0x21 controller ↔ PSU), 22–16 address, 15–8 command,
7 direction (1 = to PSU), 0 "more frames follow".

| Dir | ID | Purpose |
|---|---|---|
| TX | 0x108040FE | Telemetry request, eight zero bytes (every 1 s) |
| RX | 0x1081407F | One telemetry register per frame |
| RX | 0x1081407E | Last frame: `01 83` + 6 bytes; bytes 4–7 = alarm/status word (Huawei guide, Appendix A) |
| TX | 0x108150FE | Info request (once after polling starts) |
| RX | 0x1081507F / 7E | Info registers 00 01 … 00 06 |
| TX | 0x1081D2FE | E-label request (once, after the info) |
| RX | 0x1081D27F / 7E | E-label: 2-byte part number + 6 ASCII bytes per frame |
| TX | 0x108180FE | Set register |
| RX | 0x1081807E | Set response |
| TX | 0x108182FE | Get register (diagnostic probe, on request only) |
| RX | 0x1081827E | Get response |
| RX | 0x1001117E | Broadcast `00 01 00 0r 00 00 ll ll`: r = 0 ready, l = load |
| RX | 0x100011FE, 0x108111FE, 0x108081FE | Other broadcasts (counted) |

## Telemetry (0x1081407F)

Bytes 0–1 = `01 <register>`, bytes 4–7 = big-endian raw value.

| Register | Field (API key) | Decode |
|---|---|---|
| 0x0E | `operating_hours` | raw (hours) |
| 0x70 | `input_power_w` | raw / 1024 |
| 0x71 | `input_frequency_hz` | raw / 1024 |
| 0x72 | `input_current_a` | raw / 1024 |
| 0x73 | `output_power_w` | raw / 1024 |
| 0x74 | `efficiency_pct` | raw / 1024 × 100 |
| 0x75 | `output_voltage_v` | raw / 1024 |
| 0x76 | `max_output_current_a` | raw / 20: current limit in effect |
| 0x78 | `input_voltage_v` | raw / 1024 |
| 0x7F | `output_temperature_c` | signed raw / 1024 |
| 0x80 | `input_temperature_c` | signed raw / 1024 |
| 0x81 | `output_current_a` | raw / 1024 (fast) |
| 0x82 | `output_current_filtered_a` | raw / 1024 (slow) |

## Info and E-label

- Info register 00 01: `(bytes 4–5 & 0x3FF) / 2` = nominal current (52 A on the reference unit).
  Display only.
- 00 02: serial; 00 03 + 00 04: ASCII barcode; 00 05: hardware / DC-DC / PFC versions; 00 06:
  slot.
- E-label: about 300 bytes of `Key=Value` text (BoardType, BarCode, Item, Description,
  Manufactured, VendorName, ...), 51 frames on the reference unit.

## Settings (0x108180FE)

Payload `01 <register> 00 00 00 00 <hi> <lo>`.

| Register | Setting | Encoding | Gateway limit |
|---|---|---|---|
| 01 00 | Online voltage | V × 1024 | 41.5 … **48.0 V** |
| 01 01 | Offline voltage (non-volatile) | V × 1024 | 48.0 … **48.0 V** |
| 01 03 | Online current limit | A × 20 | 0 … 62.5 A (raw 1250) |
| 01 04 | Offline current limit (non-volatile) | A × 20 | 0 … 62.5 A |

- 48.0 V (`HARD_MAX_VOLTAGE_V`) is a compile-time ceiling in `encode_setting()`, checked on the
  value and on the encoded raw word. The rectifier's offline minimum is 48.0 V.
- No other register (OVP 01 02, fan, standby, ...) can be encoded. Power off / on (01 31 = 01 /
  00) are separate fixed frames in `protocol.h`.
- Encoding truncates: the raw value never exceeds the request.
- Current scale: 20 per amp, as `MAX_CURRENT_MULTIPLIER` in r4850.c. Other sources use 30, or
  1024 per 100 % of nominal (19.7 per amp at 52 A). 20 sends the lowest raw value for a given
  request, and it is accurate on the reference unit.
- Response 0x1081807E: success = byte 0 `0x01` and the same register and raw value. Anything
  else with byte 0 ≠ `0x01` is a rejection. A success with another value is a mismatch.
- One command at a time, 1 s ACK timeout, no retries, at least 300 ms between commands.

## Power off / on (0x108180FE, register 01 31)

`01 31 00 01 00 00 00 00` switches the output off, `01 31 00 00 00 00 00 00` back on. Huawei's
guide calls 0x131 "Emergency shutdown control" (0x00 default, 0x01 shutdown). The ACK echoes the
request with byte 0 = `01`. Measured: the output stays off with or without CAN traffic (red
LED), alarm bit 9 (module shut down) is set, and a mains power cycle of about 30 s clears it.
Standby (01 32 = 01) is not used, because the rectifier switches itself back on about 66 s after
the last CAN frame.

## Get (0x108182FE): settings are not readable

Measured: `01 00`, `01 01`, `01 03`, `01 04` all answer `21 xx 00 00 00 00 00 00` (status 0x21 =
error). patagonaa reports the same: get works only for status registers.

## Test vectors (tests/test_main.cpp)

- Poll: 0x108040FE `00 00 00 00 00 00 00 00`
- 48.0 V online: 0x108180FE `01 00 00 00 00 00 C0 00`; offline: `01 01 00 00 00 00 C0 00`
- 10 A online: `01 03 00 00 00 00 00 C8`; offline: `01 04 00 00 00 00 00 C8`
- 0x1081407F `01 75 00 00 00 00 D5 C8` → 53.4453125 V
- 0x1081407F `01 76 00 00 00 00 04 6A` → 56.5 A limit
- 0x1081807E `21 00 00 00 00 00 C0 00` → rejected
- Info `00 01 00 00 40 68 0E 27` → 52 A nominal
