# Proposed REST API v1

Design contract, not implemented. Existing ESP32-C5 application is the client; gateway is a Wi-Fi station on same LAN. JSON over HTTP. DHCP reservation or mDNS optional; no hardcoded IP. No broker, cloud service or raw CAN tunnel.

## Runtime

| Method | Path | Purpose |
|---|---|---|
| GET | /telemetry | Cached measurements in engineering units |
| GET | /status | Firmware, connectivity, CAN health, commissioning state |
| PUT | /voltage | Set volatile voltage: `{"voltage_v":48.0}` |
| PUT | /current | Set volatile limit: `{"current_a":10.0}` |
| POST | /control/release | Latch release; cease CAN transmissions |
| POST | /control/rearm | Explicitly resume read-only polling, not setpoints |
| POST | /control/lease | Renew supervised client lease when enabled |

Require provisioned unique bearer token on every endpoint. Plain HTTP for isolated trusted LAN development only; no internet exposure. Use TLS or protected network for broader deployment. No credentials in source/logs. Validate JSON shape, exact keys, finite numeric values, size and commissioned bounds. Rate-limit writes. Configuration writes require a distinct admin credential and locally armed commissioning window. Release must remain available when writes are otherwise locked.

Example GET /telemetry (illustrative, not measured):

```json
{
  "schema_version": 1,
  "valid": true,
  "age_ms": 240,
  "output_voltage_v": 48.0,
  "output_current_a": 1.2,
  "max_output_current_a": null,
  "max_output_current_raw": 400,
  "output_power_w": 57.6,
  "input_voltage_v": 230.0,
  "input_current_a": 0.28,
  "input_frequency_hz": 50.0,
  "input_power_w": 64.4,
  "input_temperature_c": 27.0,
  "output_temperature_c": 28.0,
  "efficiency_pct": 89.4
}
```

Track per-field timestamps; null for absent/stale values (proposed 3 s threshold); valid=false when essential fields absent/stale; age_ms is age of oldest required sample or null if not established. Released state explicitly marks telemetry unavailable/stale when polling stops. Never return fabricated zero values. GET /status includes firmware, uptime, CAN state (starting/online/stale/bus_off/released), counters, Wi-Fi, last ACK/error, commissioning lock, factor verification, offline verification state, control policy and lease state. No secrets.

Single outstanding command across runtime and commissioning. A positive matching PSU ACK is required for 200 success; measured voltage/current is separate. No automatic write retries. Proposed ACK timeout 1000 ms; timeout means outcome unknown. Require reconciliation before any further ambiguous command. Example ACK response `{"accepted":true,"parameter":"voltage_v","requested":48.0,"acknowledged":48.0}`.

| HTTP | Meaning |
|---|---|
| 200 | Success or cached read with validity metadata |
| 400 | Malformed JSON or wrong field/type |
| 401 | Invalid credentials |
| 403 | Not authorized, uncommissioned or calibration required |
| 409 | Busy or unresolved command |
| 422 | Outside limits |
| 503 | CAN unavailable, stale, or rectifier rejects command (distinct error codes) |
| 504 | ACK timeout; outcome unknown |

Errors: `{"error":"machine_readable_code","message":"explanation"}`.

## Local web configuration page / API

`GET /setup` serves a minimal page for setup and diagnostics (no external JS/CDN dependency). It uses the authenticated endpoints below. Do not expose secrets in GET responses. Setup mode can be armed via local serial/physical confirmation and expires. Never use an open or default-password setup AP.

| Method | Path | Purpose |
|---|---|---|
| GET | /config | Network metadata, limits, current factor, fallback status, policy |
| PUT | /config/network | Provision network; report reconnect requirement |
| PUT | /config/limits | Set approved bounds and calibration metadata; invalidate dependent verification when changed |
| PUT | /config/control-policy | Hold or release-on-lease-expiry; configure bounded lease duration |
| POST | /config/fallback/preserve | Record existing values as user-reported; no CAN writes |
| POST | /config/fallback/program | Explicitly program two NV values (selectors 01 and 04) |
| POST | /config/fallback/test | Start controlled release test; stop all CAN TX |
| POST | /config/fallback/verify | Record physical measurements and tester confirmation |

Program body example (illustrative only): `{"voltage_v":48.0,"current_a":10.0,"confirm":true}`. Show a separate confirmation screen with exact values, previously reported/acknowledged values or unknown, and persistent effect warning. Require calibrated factor, healthy CAN, commissioned limits and local enable. Use a staged token or equivalent single-use confirmation tied to exact parameters; do not rely solely on boolean. Distinguish each ACK, partial application, unknown outcome and verified-by-test state. Do not claim NV readback unless documented/tested. Preserve mode must not write CAN. Test mode does not silently rearm. Verification records actual measured fallback voltage/current, timeout, power-cycle result and date; it is not an automatic safety guarantee.

Config changes affecting safety invalidate previous verification as needed. Use versioned NVS, validate at load, fail closed on missing/corrupt config. Store release latch durably. No auto-replay of online or offline setpoints.
