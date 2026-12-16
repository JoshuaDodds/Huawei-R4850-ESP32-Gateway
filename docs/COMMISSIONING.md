# Commissioning

**Hard rule:** my rectifier's output must never exceed 48–49 V. The equipment on it has a 50 V
absolute maximum input. The gateway can only ever send 48.0 V (see [AGENTS.md](../AGENTS.md)).

## How the rectifier behaves

- **Offline mode:** no controller is talking to it. It uses its stored (non-volatile) offline
  voltage and current limit. It returns to offline about 60 s after the last CAN frame
  (beyondlogic).
- **Online mode:** a controller is talking to it. It uses the volatile online values. These start
  from the offline values when it enters online mode, so polling alone does not change the
  output. I measured this on my unit (results below).
- The settings cannot be read back over CAN. The only readback is register 0x76 (current limit
  in effect) and the measured output voltage.

## What the gateway does

| Situation | Behaviour |
|---|---|
| First boot (nothing stored) | Released: the CAN controller is listen-only and sends nothing, not even ACK bits |
| Release (UI button or API) | Stops all CAN transmissions at once. Stored across reboots. The rectifier returns to offline after ~60 s |
| Start polling (UI or API, confirmed) | Sends the telemetry request every second, plus info and E-label once. Never sends a setting |
| Output above 48.8 V | Releases at once and latches an over-voltage trip (stored across reboots). Polling stays blocked until I clear the trip |
| Settings change (UI or API, confirmed) | Writes offline, then the same online value; waits for each ACK. No retries; no answer = unknown outcome, further writes blocked until I acknowledge it |
| Wi-Fi lost | Keeps polling on CAN, sends nothing else |
| CAN lost / bus-off | Telemetry goes stale, writes are refused; the controller recovers by itself with backoff |
| Gateway reboot | Restores the release latch and trip; never replays a setting |
| Rectifier output off | The gateway is powered from it, so it is off too |

## First bring-up on a rectifier

1. Flash the factory image ([DEVELOPMENT.md](DEVELOPMENT.md)). The gateway starts released.
2. Open the UI and expand *CAN bus & diagnostics*. The rectifier's broadcasts must show up under
   *IDs seen* (0x1001117E, 0x100011FE). If not, check wiring and CAN-H/L.
3. Disconnect anything valuable from the rectifier output and put a meter on it.
4. **Start polling.** Online mode starts at the stored offline voltage. A rectifier with factory
   settings is at 53.5 V. Check the meter, and the output voltage in the UI.
5. If the stored voltage is not 48.0 V, press **Write 48.00 V** (offline and online), then set the
   current limit. Check that *In effect* matches and the meter reads about 48 V.
6. Release, wait over 60 s, and check the meter again (offline mode). Power-cycle the mains and
   check again.

## My results (R4850G2 EN1MRC5G1A1, manufactured 2014-04-29)

| Date | Test | Result |
|---|---|---|
| 2026-12-16 | Listen-only (v0.1.0) | Broadcasts seen. With nobody ACKing, the rectifier retransmits 0x1001117E continuously (~63/s) |
| 2026-12-16 | First poll, nothing connected (v0.1.0) | Meter: 48.11 V (±0.08) before and after, polling or not. Online entry does not change the output |
| 2026-12-16 | Current limit in effect (0x76) | Raw 1000 = 50.0 A |
| 2026-12-16 | 0x82 read of the setting registers (v0.2.0) | Refused (status 0x21) for 01 00, 01 01, 01 03, 01 04 |
| 2026-12-16 | Info / E-label (v0.2.0) | Nominal current 52 A, 65 operating hours, versions HW 256 / DC-DC 513 / PFC 513 |
| 2026-12-16 | Settings via the UI (v0.2.1): 48.0 V and 40 A | All four writes acknowledged. 0x76 then read raw 800 = 40.0 A, matching. The gateway kept the acknowledged offline values across a reboot |
| 2026-12-16 | Operating hours (0x0E) | Went from 65 to 66 during the session: a live counter |

I stored my offline voltage of 48 V with r4850.c (`-s`) before this gateway existed. With those
stored values, 0x76 reads 50.0 A.

## Settings

The settings card in the UI (and `POST /api/v1/settings`) has two controls:

- **Current limit:** 0–62.5 A. It is sent as amps × 20, the factor r4850.c uses; I found it
  accurate on my unit. The request is truncated, never rounded up.
- **Write 48.00 V:** the only voltage the firmware can send. It is also the lowest offline voltage
  the rectifier accepts. I use it to provision a new unit.

Each write needs a confirmation in the UI. It sends offline first, then online, and shows each
acknowledgement. Afterwards *In effect* (0x76) shows the new current limit with a ✓. The gateway
remembers the acknowledged offline values in its own flash, because the rectifier can't be asked
for them. Each write also writes the rectifier's non-volatile memory, so I change settings only
occasionally.

References: [beyondlogic: modes of operation](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/#modes_of_operation),
[protocol](CAN-PROTOCOL.md), [API](API.md).
