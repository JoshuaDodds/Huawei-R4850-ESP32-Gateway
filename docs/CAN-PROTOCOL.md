# Huawei R4850G2 CAN protocol

Reference: [owner's Linux example](https://github.com/JoshuaDodds/Huawei_R4850G2_CAN/blob/main/r4850.c), GPL-3.0, Craig Peacock; [upstream](https://github.com/craigpeacock/Huawei_R4850G2_CAN); [BotoX ESP32 code](https://github.com/BotoX/huawei-r48xx-esp32) (verify license and compatibility before reuse). Protocol verified against Linux example; hardware not yet tested.

## Transport

Classical CAN, 125000 bit/s, extended 29-bit IDs, eight data bytes. No CAN-FD. IDs exclude SocketCAN flag bits; set extended flag separately. Single rectifier MVP. Local poll interval 1000 ms, independent of Wi-Fi during normal operation.

| Direction | ID | Function |
|---|---|---|
| TX | 0x108040FE | Telemetry request, eight zero bytes |
| RX | 0x1081407F | Telemetry parameter |
| RX | 0x1081407E | End/ACK per reference |
| TX | 0x108180FE | Setpoint |
| RX | 0x1081807E | Setpoint ACK/error |
| RX | 0x1001117E | Unsolicited status/current sample |
| RX | 0x108111FE | Status |
| RX | 0x100011FE / 0x108081FE | Other unsolicited status |
| RX | 0x1081D27F | Description |

Validate extended flag, no RTR, DLC=8, recognized ID and message type. Unknown IDs/parameters are debug counters. Unsolicited traffic alone does not establish fresh polled telemetry.

## Telemetry decoding

Byte 1 selects parameter; bytes 4–7 contain big-endian unsigned 32-bit raw value in reference. Use explicit shifts, no unaligned casts.

| Selector | Field | Decode |
|---|---|---|
| 0x70 | input_power_w | raw / 1024 |
| 0x71 | input_frequency_hz | raw / 1024 |
| 0x72 | input_current_a | raw / 1024 |
| 0x73 | output_power_w | raw / 1024 |
| 0x74 | efficiency_pct | raw / 1024 × 100 |
| 0x75 | output_voltage_v | raw / 1024 |
| 0x76 | max_output_current_a | raw / calibrated factor |
| 0x78 | input_voltage_v | raw / 1024 |
| 0x7F | output_temperature_c | raw / 1024 |
| 0x80 | input_temperature_c | raw / 1024 |
| 0x81 | output_current_a | raw / 1024 |
| 0x82 | alternate output current | retain raw, semantics uncertain |

0x81 is actual current in reference; don't substitute 0x82. Signed temperature and status bits need hardware validation. Amp-hour integration optional; use actual elapsed time and valid samples.

## Commands

Payload: 01 <selector> 00 00 00 00 <value_hi> <value_lo>. Encode finite bounded inputs as unsigned 16-bit integers. Define/test rounding policy (reference truncates). Match ACK selector and returned raw value to single outstanding command, inspect error flag byte 0 & 0x20. Reject errors and timeouts; no automatic retries. Quarantine ambiguous/late ACKs before sending another command.

| Selector | Purpose | Encoding |
|---|---|---|
| 0x00 | Online voltage | V × 1024 |
| 0x01 | Non-volatile offline voltage | V × 1024 |
| 0x03 | Online current limit | A × calibrated factor |
| 0x04 | Non-volatile offline current limit | A × calibrated factor |

Offline selectors only via explicit commissioning interface, not regular runtime endpoints. No raw CAN injection or overvoltage commands.

### Golden test vectors (not startup commands)

- Poll: 0x108040FE, 00 00 00 00 00 00 00 00.
- 48.0 V online: 0x108180FE, 01 00 00 00 00 00 C0 00.
- 48.0 V offline: 0x108180FE, 01 01 00 00 00 00 C0 00.
- 10 A at factor 20 online: 0x108180FE, 01 03 00 00 00 00 00 C8; offline selector 04.
- 10 A at factor 30 online: 0x108180FE, 01 03 00 00 00 00 01 2C.
- RX 0x1081407F, 01 75 00 00 00 00 D5 C8 -> 53.4453125 V.
- Error ACK 0x1081807E, 21 00 00 00 00 00 C0 00 -> reject.

## Limits and fallback

Reference uses current factor 20; other references use 30. Neither is assumed correct for every unit. Report raw current-limit until calibrated. Block normal current writes and NV current programming until factor verified. A restricted local bench-only calibration mode with independent current protection and rated load is permissible; never use an unprotected battery.

[Reference article](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/#modes_of_operation) reports online voltage 41.5–58.5 V, offline 48–58.5 V, current up to 60 A. These are candidate protocol bounds, not safe universal load limits. Commission narrower limits; account for nameplate power and thermal derating.

Online settings are volatile; roughly 60 seconds after valid CAN traffic stops, rectifier may revert to stored offline values. Verify actual timeout and startup behavior. Wi-Fi loss alone does NOT cause this if gateway keeps polling. No automatic replay of stale online or offline setpoints on boot/reconnect. See [commissioning](COMMISSIONING.md).
