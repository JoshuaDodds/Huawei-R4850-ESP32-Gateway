# Configuration and fail-safe commissioning

## Preserve existing safe defaults

Project owner has already programmed safe non-volatile voltage and current fallback settings in their PSU. Their numeric values are unspecified: obtain from owner if needed, never invent or overwrite them. New builders must select fallback values suitable for their load and verify them independently before enabling remote writes.

Two distinct stores: gateway NVS holds Wi-Fi settings, limits, calibration, desired/last acknowledged offline values and commissioning metadata; Huawei NV memory holds the actual independent offline fallback. Writing gateway NVS does not configure the PSU.

## Configuration interface

Provide a small authenticated local web configuration page backed by the API in [API.md](API.md). Initial access/provisioning may use USB serial; no open setup AP or universal default password. Explicit commissioning mode is disabled by default and time-limited, enabled locally (e.g. serial or physical confirmation). Separate sections:

- Network: SSID, credentials, hostname; secrets never echoed/logged.
- Operating limits: permitted online min/max voltage, current and power; current scaling factor and calibration verification.
- Offline fallback: desired fallback voltage/current, last acknowledged values, verification state and date. Show unknown rather than implying readback if no proven NV query exists.
- Actions: preserve existing settings / program fallback / test fallback / explicitly mark verified after physical measurement.
- Runtime control is separate, volatile only.

Persistent programming requires deliberate confirmation showing old known values (or unknown), new values, warning of effect after CAN timeout/power-cycle, and explicit local commissioning enablement. Validate both against limits and calibrated current factor. Send selectors 0x01 and 0x04, one at a time; require matching success ACK. Record each result separately; if either fails, report partial/unknown state and require manual reconciliation. No automatic retries, boot-time programming, periodic NV writes, factory resets or guessed rollback values. An ACK is not proof of persistence; mark unverified until bench test. Protect against flash wear. No write if user selects preserve existing; record user-provided settings as reported, not read back.

## How to verify

1. Use safe test load, independent meter and rated current measurement; avoid sensitive loads. Establish load-specific fallback voltage/current, and narrower allowed online ranges.
2. Calibrate current scaling (factor 20 vs 30) with conservative independent protection and suitable load. Verify actual limit, not just decoded ACK.
3. For an already configured PSU choose Preserve Existing; for a new unit use explicit Program Fallback (or the reference Linux utility with `-s`, noting it also sets online values). Confirm each ACK; no automatic write at startup.
4. Set a distinguishable safe online test value in controlled commissioning mode. Initiate a controlled offline test: gateway must suspend **all CAN TX**, including polling, for longer than the observed timeout; use listen-only or disable controller if necessary to avoid traffic. Ensure no other controller is keeping the PSU online.
5. Observe physical voltage and current limit under safe test conditions; confirm offline behavior and actual elapsed timeout (reference ~60 s, not guaranteed). Cycle PSU power safely and verify defaults again. Resume CAN read-only and confirm no automatic replay.
6. Record measurements, timeout, model/serial if available locally, date, tester, and configured limits. Keep normal remote writes locked until verification is complete. If an offline parameter cannot be verified, show unverified. Local commissioning-only test writes are the narrowly bounded exception to the normal lock.

## Failure policy

| Event | Desired behavior |
|---|---|
| Client/Wi-Fi loss | Proposed default: keep local CAN polling; hold last acknowledged online values; no new writes. Configurable alternative: release control after a supervised client lease expires. |
| Explicit release / configured lease expires | Stop ALL CAN TX and allow rectifier fallback; don't send keepalives that defeat the timeout. No implicit rearm on reconnect. |
| CAN disconnect / bus-off | Reject writes, flag stale telemetry, recover controller with bounded backoff; do not replay setpoints; remain released until explicit rearm if fallback was triggered. |
| MCU reboot | Read-only startup; no persisted online replay or NV writes. If prior state unknown, do not claim a safe fallback occurred. Persist a release latch across reboot so intentional release is not defeated. |
| PSU output loss | Gateway loses power if self-powered. No remote wake until independent auxiliary supply provided. |
| Ambiguous write result | Report unknown outcome, require reconciliation before further writes. |

Wi-Fi loss and CAN loss are not equivalent. A client lease is separate from network association or HTTP connection closure. Proposed default hold policy needs owner review before deployment; select fallback-on-lease-loss if required by load safety. For safety-critical use, independent hardware protection is necessary; software and stored defaults cannot guarantee a safe state.

References: [Huawei modes of operation](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/#modes_of_operation), [protocol](CAN-PROTOCOL.md).
