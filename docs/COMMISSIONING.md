# Commissioning

> [!IMPORTANT]
> The rectifier output must never exceed 48–49 V: the equipment on it has a 50 V absolute
> maximum input. The gateway can only ever send 48.0 V (see [AGENTS.md](../AGENTS.md)).

## Rectifier behaviour

- **Offline mode:** no controller is talking to the rectifier. It uses its stored (non-volatile)
  offline voltage and current limit, and returns to offline about 60 s after the last CAN frame
  (beyondlogic).
- **Online mode:** a controller is talking to the rectifier. It uses the volatile online values.
  These start at the voltage the unit is running at when it enters online mode, so polling a
  running unit does not change its output (see the test log below).
- **Power-up:** the tested unit comes up at 46.0 V (46.11 V measured) and moves to its stored
  offline voltage within a few seconds. A controller that talks to it during those seconds holds
  it at 46 V until a voltage is written. The gateway's start-up hold-off prevents this.
- Settings cannot be read back over CAN. The only readbacks are register 0x76 (current limit in
  effect) and the measured output voltage.

## Gateway behaviour

| Situation | Behaviour |
|---|---|
| Every boot | Start-up hold-off: the CAN controller is listen-only (sends nothing, not even ACK bits) until the rectifier has been heard for 20 s without a gap over 2 s and without a "not ready" report. Settings requests are refused with 503 meanwhile |
| After the hold-off | Polls: telemetry request every second, plus info and E-label once. Never sends a setting on its own |
| Rectifier silent for 10 s | Stops transmitting and holds off again until the rectifier has been heard for 20 s |
| Output above 48.8 V while polling (first time this boot) | Writes 48.0 V online, then offline, immediately; the output must read 48.5 V or less within 3 s. A missing or refused ACK, or an output that stays high, leads to power off (next row) |
| Output above 48.8 V otherwise (second time this boot, during the hold-off, or after a failed correction) | Power off (01 31 = 01) immediately, resent once if not acknowledged. The red LED lights; the output and the gateway stay off until the mains are cycled. If power off fails too, the gateway goes silent until it reboots |
| Settings change (UI or API, confirmed) | Writes offline, then the same online value, waiting for each ACK. No retries; a missing answer is an unknown outcome, and further writes are blocked until it is acknowledged |
| Power off (header button or API, confirmed) | Sends 01 31 = 01 once. The output switches off and stays off, and the gateway with it. Mains off for about 30 s, then on, brings both back |
| Power on (header button while bit 9 is set, or API, confirmed) | Sends 01 31 = 00 once. The output returns at the stored offline voltage. Only reachable when the gateway has another power source |
| Wi-Fi lost | Keeps polling on CAN and sends nothing else |
| CAN lost / bus-off | Telemetry goes stale and writes are refused; the controller recovers on its own with backoff |
| Gateway reboot | No setting is ever replayed |
| Rectifier output off | The gateway is powered from it, so it is off as well |

## First bring-up

1. Disconnect all equipment from the rectifier output and connect a voltmeter.
2. Flash the factory image ([Development](DEVELOPMENT.md)). The gateway starts polling after the
   start-up hold-off.
3. Open the UI and expand *CAN bus & diagnostics*. The rectifier's broadcasts (0x1001117E,
   0x100011FE) must appear under *IDs seen*. If they don't, check the wiring and CAN-H/CAN-L.
4. A rectifier with factory settings runs at 53.5 V. Right after the hold-off the gateway detects
   this, writes 48.0 V online and offline, and the UI shows *Over-voltage corrected*. Confirm the
   meter reads about 48 V. If the rectifier powers off instead (red LED), it did not accept the
   setting in time: cycle the mains and check again, as the offline write may still have taken
   effect.
5. Set the current limit and check that *In effect* matches.
6. Cycle the mains and check the meter again before connecting any equipment.

## Test log

Reference unit: R4850G2, board type EN1MRC5G1A1, manufactured 2014-04-29.

| Date | Test | Result |
|---|---|---|
| 2026-12-16 | Listen-only (v0.1.0) | Broadcasts received. With no node ACKing, the rectifier retransmits 0x1001117E continuously (~63/s) |
| 2026-12-16 | First poll, no load (v0.1.0) | 48.11 V (±0.08) before and after, polling or not. Entering online mode does not change the output |
| 2026-12-16 | Current limit in effect (0x76) | Raw 1000 = 50.0 A |
| 2026-12-16 | 0x82 read of the setting registers (v0.2.0) | Refused (status 0x21) for 01 00, 01 01, 01 03, 01 04 |
| 2026-12-16 | Info / E-label (v0.2.0) | Nominal current 52 A, 65 operating hours, versions HW 256 / DC-DC 513 / PFC 513 |
| 2026-12-16 | Settings via the UI (v0.2.1): 48.0 V and 40 A | All four writes acknowledged. 0x76 then read raw 800 = 40.0 A, as expected. The acknowledged offline values persisted across a gateway reboot |
| 2026-12-16 | Operating hours (0x0E) | Incremented from 65 to 66 during the session (live counter) |
| 2026-12-16 | Mains power cycles, gateway polling from boot (v0.3.0) | Output held at 46.11 V until 48.0 V was written. Alarm bit 15 (CAN communication quality poor) set. 16 bus errors at boot |
| 2026-12-16 | Mains power cycles, gateway released or unpowered during power-up | 46.11 V for a few seconds, then 48.11 V |
| 2026-12-16 | Two mains power cycles with the start-up hold-off (v0.3.1), one immediate and one after 2 min off | 46 V briefly, then 48.11 V. First gateway reading 48.11–48.13 V, no settings written. Bit 15 set for about 4 s after the first poll, then cleared. 0 bus errors |
| 2026-12-16 | Mains off, gateway polling (v0.3.1) | The rectifier keeps answering while the output falls from 48 V to about 13 V over about 8 s, with bits 3, 9, 17 and 29 set (protection shutdown, module shut down, input undervoltage, input power failure). Then the gateway loses power |
| 2026-12-16 | Standby (01 32 = 01, v0.4.2), four runs, gateway on the buck converter | Each run ACKed with `01 32 00 01 00 00 00 00`. The output fell to 0 V within about 9 s and the gateway lost power. The rectifier switched back on by itself about 66 s after the gateway's last CAN frame, at 48.13 V; the gateway then held off, polled and sent no command. Not usable as a power off while the gateway runs from the output |
| 2026-12-17 | 01 31 = 00, then 01 31 = 01 (v0.5.1), gateway on USB | 00 on a running unit: acknowledged, no change. 01: acknowledged, output switched off. 00: output restored, never above the stored setpoint |
| 2026-12-17 | 01 31 = 01, gateway on the buck converter | The output switched off and stayed off after the gateway lost power, with the red LED lit. Mains off for about 30 s, then on: output restored |

The offline voltage of 48 V was stored with r4850.c (`-s`) before the first gateway firmware. With
those stored values, 0x76 reads 50.0 A.

## Settings

The settings card in the UI (and `POST /api/v1/settings`) offers two controls:

- **Current limit:** 0–62.5 A, sent as amps × 20, the factor used by r4850.c and verified on the
  reference unit. Requests are truncated, never rounded up.
- **Write 48.00 V:** the only voltage the firmware can send. It is also the lowest offline voltage
  the rectifier accepts, which makes it the provisioning value for a new unit.

Each write requires confirmation in the UI. The gateway sends offline first, then online, and
shows each acknowledgement. *In effect* (0x76) then shows the new current limit with a ✓. The
gateway stores the acknowledged offline values in its own flash, because the rectifier cannot
report them. Every write also writes the rectifier's non-volatile memory, so settings are meant
to be changed occasionally, not continuously.

References: [beyondlogic: modes of operation](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/#modes_of_operation),
[CAN protocol](CAN-PROTOCOL.md), [REST API](API.md).
