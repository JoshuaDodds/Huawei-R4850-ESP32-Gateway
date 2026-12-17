# REST API v1

The gateway is a Wi-Fi station on my LAN, serving JSON over plain HTTP on port 80 under
`/api/v1/`. The web UI and my other apps (the iCharger monitor) use it; there is no broker or
cloud. It answers at `huawei-gateway.local`; I also gave it a fixed address on my router.

All endpoints below run on my R4850G2 (v0.3.0). The examples are real responses from my unit,
except where they say "illustrative".

> **48 V hard cap.** No voltage above 48.0 V can be encoded, online or offline
> (`proto::HARD_MAX_VOLTAGE_V`, compile-time, host-tested). The rectifier accepts no offline
> voltage below 48.0 V, so 48.0 V is the only voltage this API can write.

## Access and transport

- No login. Anyone on my LAN can use the UI and the API. Plain HTTP: trusted LAN only. Never
  expose the gateway to the internet.
- POST requests need a `Host` header that is an IP address, a `.local` name or a name without a
  dot (else 403 `host_not_allowed`). This blocks DNS-rebinding pages, which would otherwise pass
  the origin check below.
- Cross-origin browser requests are rejected by ESPHome's origin check (blocks CSRF from other
  pages). Requests without an `Origin` header (curl, ESP32 HTTP clients) are allowed.
- ESPHome's web server registers only GET, POST and OPTIONS: writes use **POST**.
- POST needs a `Content-Length` header (send `-d ''` or a JSON body). Bodies are capped at 256
  bytes and must be a flat JSON object of numbers and booleans.
- Every response is JSON with `Cache-Control: no-store`.

## Endpoints

| Method | Path | Purpose |
|---|---|---|
| GET | `/api/v1/telemetry` | Cached measurements in engineering units |
| GET | `/api/v1/settings` | Voltage and current-limit settings: offline, online, in effect |
| POST | `/api/v1/settings` | `{"current_a":x,"confirm":true}` or `{"voltage_v":48.0,"confirm":true}`: write offline, then online |
| POST | `/api/v1/settings/clear-unresolved` | `{"confirm":true}`: acknowledge a command whose outcome is unknown |
| GET | `/api/v1/info` | Rectifier identity: nominal current, serial, versions, E-label |
| GET | `/api/v1/status` | Firmware, uptime, Wi-Fi, control state, power state, CAN health, counters, IDs seen |
| POST | `/api/v1/control/power-off` | `{"confirm":true}`: switch the rectifier output off (01 31 = 01). The gateway switches off with it |
| POST | `/api/v1/control/power-on` | `{"confirm":true}`: switch the output back on (01 31 = 00) |
| POST | `/api/v1/control/clear-trip` | `{"confirm":true}`: clear a latched over-voltage trip; polling resumes |
| POST | `/api/v1/diag/probe-settings` | `{"confirm":true}`: ask the rectifier to read 01 00/01/03/04 (0x82, read-only). Results in `/info` |
| POST | `/api/v1/energy/reset` | Reset the Ah / Wh counters |

For a client app that only needs data: poll `GET /api/v1/telemetry` once per second. `valid`
tells whether to trust it.

### GET /api/v1/telemetry

From my unit (no load):

```json
{
  "schema_version": 1, "valid": true, "state": "online", "age_ms": 607,
  "input_power_w": 0.0, "input_frequency_hz": 50.43, "input_current_a": 0.0,
  "output_power_w": 0.0, "efficiency_pct": 0.0, "output_voltage_v": 48.131,
  "max_output_current_a": 50.0, "max_output_current_raw": 1000,
  "input_voltage_v": 234.344, "output_temperature_c": 13.0, "input_temperature_c": 9.0,
  "output_current_a": 0.0, "output_current_filtered_a": 0.0, "operating_hours": 65,
  "nominal_current_a": 52.0, "output_ah": 0.0, "output_wh": 0.0, "ready": true,
  "status_bits": "000000000000"
}
```

- A field is `null` when never received, older than `stale_timeout` (3000 ms), or while an
  over-voltage trip is latched. A missing value is never sent as zero.
- `valid`: output voltage, output current and input voltage are all fresh and the gateway is
  polling. `age_ms`: age of the oldest of those three.
- `output_current_a` is register 0x81 (fast); `output_current_filtered_a` is 0x82 (slow).
- `max_output_current_a` is register 0x76, the **current limit in effect**, = raw / 20 (see
  "Current scaling").
- `output_ah` / `output_wh`: integrated from 0x81 / 0x73 per telemetry set since boot (or reset).
- `ready`: from the rectifier's 0x1001117E broadcast (byte 3 = 0).
- `status_bits`: bytes 2..7 of the 01 83 frame that ends each telemetry set, as hex (all zero is
  normal). Bytes 4..7 are the 32-bit alarm/status word of Huawei's CAN protocol guide,
  Appendix A (in patagonaa's repository), e.g. `00008000` = bit 15, CAN communication quality
  poor; bit 9 (`00000200`) = module shut down, set while the output is switched off.
- `state`: `holdoff`, `starting`, `online`, `stale`, `bus_off`, `tripped`.

### Settings

The rectifier has two sets of values (beyondlogic, patagonaa):

- **Offline** (non-volatile, registers 01 01 voltage / 01 04 current): applied when no
  controller talks to it (about 60 s after the last frame) and stored across power loss.
- **Online** (volatile, 01 00 / 01 03): applied while a controller is talking to it. They start
  at the voltage the unit runs at when it enters online mode: the offline value on a running
  unit (see the start-up hold-off below).

The rectifier **cannot be asked for its settings**: a 0x82 read of 01 00/01/03/04 answers with
error status 0x21 and zeros (probed on my unit, 2026-12-16). So:

- This gateway always writes both, offline first, then the same online value. They stay equal.
- Register **0x76** (telemetry) reads back the current limit in effect. Because online starts
  from offline and the two are kept equal, it reads back both. It may read lower if the rectifier
  derates (patagonaa: "set to and capable of").
- Output voltage is only measured, and it reads the setting closely at no load.
- The gateway remembers the offline values the rectifier acknowledged (in its own flash), and
  shows them as `remembered` after a reboot.

#### GET /api/v1/settings

```json
{
  "schema_version": 1, "writes_enabled": true, "writable": true,
  "current_raw_per_a": 20.0, "nominal_current_a": 52.0,
  "limits": {"hard_max_voltage_v": 48.0, "overvoltage_trip_v": 48.8, "online_voltage_min_v": 41.5,
             "offline_voltage_min_v": 48.0, "current_max_a": 62.5},
  "online":  {"voltage_v": {"value": null, "raw": null, "source": null, "age_s": null},
              "current_a": {"value": 20.0, "raw": 400, "source": "acknowledged", "age_s": 12}},
  "in_effect": {"current_limit_raw": 400, "current_limit_a": 20.0,
                "current_matches_setting": true, "output_voltage_v": 48.13},
  "offline": {"voltage_v": {"value": 48.0, "raw": 49152, "source": "remembered", "age_s": null},
              "current_a": {"value": 20.0, "raw": 400, "source": "acknowledged", "age_s": 13}},
  "command": {"seq": 2, "setting": "online_current", "requested": 20.0, "raw": 400, "state": "ok",
              "unresolved": false, "late_ack": false, "age_s": 12}
}
```

The values above are illustrative. `source`: `acknowledged` (this boot), `remembered`
(acknowledged before a reboot), `null` (not set through this gateway). Online values are
forgotten when the gateway stops talking (trip, or the rectifier silent for 10 s), because the
rectifier returns to offline. `writable` is true when a write
would be accepted now: writes enabled, polling, valid telemetry, no trip, nothing unresolved.

#### POST /api/v1/settings

Exactly one of `current_a` / `voltage_v`, plus `"confirm": true` (the offline value is written to
the rectifier's memory):

```bash
curl -H 'Content-Type: application/json' \
     -d '{"current_a":20,"confirm":true}' http://huawei-gateway.local/api/v1/settings
```

- Both values are validated before anything is sent. The voltage must be exactly 48.0 V (hard cap
  and rectifier minimum). The current must be 0–62.5 A (raw 0–1250). Requests are truncated,
  never rounded up: 20.07 A is sent as raw 401 = 20.05 A.
- Then 01 04 (or 01 01) is sent and the ACK awaited (1 s), then 01 03 (or 01 00). The request
  blocks until both are answered: about 0.5 s, at most about 4 s.
- A success needs an ACK with status 0x01 and the same register and value.
- **No retries.** An ACK timeout is an **unknown outcome** (504). Further writes are refused
  (`409 unresolved_command`) until `POST /api/v1/settings/clear-unresolved`. A late success ACK
  resolves it by itself.

Response (200):

```json
{"setting": "current_a", "requested": 20.0,
 "offline": {"result": "ok", "raw": 400}, "online": {"result": "ok", "raw": 400},
 "message": "offline and online settings acknowledged"}
```

| HTTP | `error` / result | Meaning |
|---|---|---|
| 400 | `bad_body`, `one_setting`, `bad_value`, `confirm_required` | Malformed request: nothing sent |
| 403 | `writes_disabled` | Build has `allow_settings_writes: false` |
| 409 | `tripped`, `busy`, `unresolved_command` | Not possible now: nothing sent |
| 422 | `invalid_value` (`above_hard_voltage_limit`, `below_range`, `above_range`, ...) | Refused by the encoder: nothing sent |
| 422 | result `rejected` | The rectifier refused: nothing changed |
| 502 | result `mismatch` | Acknowledged with another value: outcome unknown |
| 503 | `can_not_ready`, `startup_holdoff`, result `not_sent` | No telemetry, start-up hold-off, or frame not sent: nothing changed |
| 504 | result `timeout` | No ACK: outcome unknown |

If the offline write succeeded but the online one did not, the message says so. The offline
value is stored, and it applies online at the next online entry.

### Current scaling

Current is sent and reported as **raw = amps × 20**, like `MAX_CURRENT_MULTIPLIER` in Craig
Peacock's r4850.c. I found it accurate on my unit. Some sources use 30, or a ratio of
the nominal current (1024 = 100 %, i.e. 19.7 per amp at 52 A). 20 is the conservative choice:
for a given request it sends the lowest raw value, so any error makes the real limit lower,
never higher. `nominal_current_a` (from the info frame) is shown for information only.

### GET /api/v1/info

Read once from the rectifier after polling starts (0x50 info, 0xD2 E-label). My unit (serial
numbers replaced):

```json
{
  "info_complete": true, "nominal_current_a": 52.0, "serial": "XXXXXXXXXXXX",
  "barcode": "2102310FFAXX",
  "versions": {"hardware": 256, "dcdc_software": 513, "pfc_software": 513},
  "elabel_complete": true,
  "elabel": {"board_type": "EN1MRC5G1A1", "bar_code": "2102310FFAXXXXXXXXXX", "item": "02310FFA",
             "description": "Function Module,R4850G2,EN1MRC5G1A1,1U 3000W Rectifier,Power Only",
             "manufactured": "2014-04-29", "vendor": "Huawei", "model": null},
  "elabel_text": "/$[ArchivesInfo Version]\r\n...",
  "register_get_probe": [{"register": "01 00", "sent": true, "answered": true, "status": 33,
                          "value": "00 00 00 00 00 00"}, "..."]
}
```

### GET /api/v1/status (abridged)

```json
{
  "schema_version": 1,
  "firmware": {"name": "huawei-r4850-gateway", "version": "0.3.0", "esphome": "2026.12.0"},
  "uptime_s": 3600,
  "wifi": {"connected": true, "ssid": "...", "rssi_dbm": -39, "ip": "192.0.2.10"},
  "control": {"state": "polling", "overvoltage_trip": false, "overvoltage_trip_v": null,
              "voltage_hard_max_v": 48.0, "overvoltage_trip_threshold_v": 48.8,
              "overvoltage_correction": {"state": "idle", "detected_v": null, "verify_v": 48.5, "age_s": null},
              "settings_writes": "enabled", "power_control": "enabled", "output_shut_down": false,
              "policy": "hold"},
  "can": {"state": "online", "bitrate": 125000, "controller": "normal", "controller_failed": false,
          "error_state": "active", "bus_off": false, "tx_error_counter": 0, "rx_error_counter": 0,
          "bus_errors": 0, "tx_failed": 0, "rx_dropped": 0, "bus_off_recoveries": 0,
          "rectifier_seen": true, "last_rx_age_ms": 150, "telemetry_valid": true,
          "poll_interval_ms": 1000, "stale_ms": 3000,
          "startup_holdoff": {"active": false, "heard_ms": 120000, "required_ms": 20000},
          "counters": {"polls_sent": 27, "poll_failures": 0, "frames_rx": 511, "telemetry_frames": 351,
                       "unsolicited_rx": 76, "acks_rx": 0, "stray_acks": 0, "commands_sent": 0,
                       "reads_sent": 2, "invalid_frames": 0, "unknown_ids": 0, "unknown_fields": 0,
                       "foreign_tx_ids": 0, "overvoltage_trips": 0, "overvoltage_corrections": 0},
          "load_raw": 0,
          "ids": [{"id": "0x1001117E", "count": 42, "age_ms": 120, "data": "00 01 00 00 00 00 00 00"}]}
}
```

- `state`: `polling`, or `tripped` while an over-voltage trip is latched.
- `overvoltage_correction`: `state` is `idle`, `running`, `done` or `failed` (this boot);
  `detected_v` is the reading that started it, `age_s` the time since.
- `output_shut_down`: alarm bit 9 (module shut down) from the latest telemetry; `null` without
  live telemetry.
- `foreign_tx_ids` counts frames carrying this gateway's own TX IDs. Non-zero means another
  controller is on the bus.
- `ids` lists the last 16 distinct IDs with their last payload.
- `startup_holdoff`: `active` while the gateway waits; `heard_ms` is how long the rectifier has
  been heard without a gap (`null` if not); `required_ms` is the configured hold-off.

### Polling, hold-off and trip

- The gateway always polls once the start-up hold-off is over. There is no release.
- **Start-up hold-off:** after every boot the TWAI controller is **listen-only** (no frames, ACK
  bits or error frames) until the rectifier has been heard for 20 s (`startup_holdoff`,
  5–120 s) without a gap over 2 s and without a "not ready" broadcast. If the rectifier is
  silent for 10 s, the gateway stops transmitting and holds off again. My rectifier powers up at
  46 V for a few seconds; polling during that time held it there.
- **Over-voltage correction:** the first output reading above 48.8 V while polling (once per
  boot) writes 48.0 V offline, then online, with the usual ACK checks and no retries. Then the
  output must read 48.5 V or less within 20 s of the detection. User commands are refused
  (`busy`) meanwhile, and a queued one is dropped. A refused, missing or unknown ACK, an output
  that stays high, or a second over-voltage in the same boot trips.
- **Over-voltage trip:** switches the controller to listen-only at once and latches the trip,
  across reboots. A reading above 48.8 V during the start-up hold-off (another controller
  polling) trips without a correction. No polls, reads, settings or keepalive; within
  about 60 s the rectifier returns to its offline values. `clear-trip` clears it and polling
  resumes (after the hold-off, if it applies).
- While polling the gateway sends: `0x108040FE` (telemetry request) every second; once per boot,
  `0x108150FE` (info) and `0x1081D2FE` (E-label); settings only on request; the 0x82 probe
  only on request.

### Power off / on

`POST /api/v1/control/power-off` sends `0x108180FE 01 31 00 01 00 00 00 00`, and
`POST /api/v1/control/power-on` sends `01 31 00 00 00 00 00 00`. Both take `{"confirm":true}`,
send once and wait for the ACK, with the same gates and outcomes as a setting (one command at a
time, no retries, timeout = unknown outcome). They need `allow_power_control: true` in the
build (403 `power_control_disabled` otherwise). The register is 0x131 ("Emergency shutdown
control", 0x00 default, 0x01 shutdown) in Huawei's guide.

- On my unit power-off switches the output off (red LED) and it stays off, with or without CAN
  traffic. The gateway runs from that output and switches off with it. Switching the mains off
  for about 30 s and on again brings both back.
- power-on switches the output back on at the stored offline voltage. It only helps when the
  gateway has another power source. It ends the start-up hold-off first if it is active (the
  rectifier may report "not ready" while its output is off, so the hold-off would never end),
  then waits up to 6 s for live telemetry. Nothing is sent before that.
- The response carries `ack_byte0` (`01` = accepted) when the rectifier answered.

```json
{"command": "power_off", "result": "ok", "ack_byte0": "01",
 "message": "power off acknowledged: the output switches off"}
```

The UI shows **Power off** in the header, and **Power on** while `output_shut_down` is true.

### Other errors

`{"error":"code","message":"..."}`. 403: `host_not_allowed` (POST), `power_control_disabled`.
404: unknown path. 405: wrong method. 413: body over 256 bytes. 409 on clear-trip:
`not_tripped`.

## ESPHome entities

The same values are ESPHome sensors (`Output Voltage`, `Operating Hours`, `CAN State`,
`Control State`, `Telemetry Valid`, ...). They are readable through the native API (Home Assistant)
and the web server's `/events` stream. No controllable entity exists, so nothing outside
`/api/v1` can transmit on CAN.

## Behaviour on client loss

Clients don't hold a lease. If Wi-Fi or a client goes away, the gateway keeps polling and keeps
the last settings (`"policy": "hold"`).

Every settings write also writes the rectifier's non-volatile memory. That suits occasional
changes, not continuous current regulation from a client.
