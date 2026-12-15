# Implementation plan / POA

Status: not started. Work in small reviewable milestones, with a working build and tests before moving on. The owner will perform bench steps when hardware arrives. Do not infer hardware acceptance from a compile or simulator test.

## Design decisions

- Dedicated Waveshare ESP32-C5 gateway, classical CAN at 125 kbit/s with extended IDs, proposed GPIO4 TX/GPIO5 RX.
- Prefer native ESP-IDF with a pinned C5-capable stable release (candidate 5.5.x or newer; validate exact toolchain). New on-chip TWAI node API, not legacy original-ESP32 driver. [C5 TWAI docs](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32c5/api-reference/peripherals/twai.html). No CAN-FD frames; explicitly set classic flags. Verify flash/PSRAM target and board serial console settings.
- REST/JSON over LAN; local protocol logic and 1 Hz polling, no external broker. Lightweight static local setup page; no cloud dependency.
- Read-only by default; commissioning, current calibration and verified offline settings before normal remote writes. Owner's existing fallback preserved.
- Candidate defaults: poll 1000 ms, stale 3000 ms, ACK timeout 1000 ms. All subject to test. No setpoint defaults or guessed safe values.

## Proposed layout

```text
CMakeLists.txt
sdkconfig.defaults
main/                   # app startup / wiring
components/
  can_transport/        # TWAI adapter, queues, bus state
  huawei_protocol/      # pure codecs and golden vectors
  rectifier_service/    # polling, cache, command serializer, release state
  gateway_config/       # versioned NVS, commissioning and calibration
  network/              # Wi-Fi lifecycle and provisioning
  http_api/             # authenticated REST and setup page
  diagnostics/          # counters, logging, firmware version
tests/                  # host unit tests, fake CAN and integration tests
examples/               # minimal ESP32 client after API stabilizes
docs/                   # hardware and acceptance results
```

Keep protocol layer independent of ESP-IDF headers for host testing. Choose C/C++ appropriate to components; document toolchain and exact commands. No unnecessary frameworks or feature expansion.

```mermaid
flowchart TD
  HTTP[HTTP API / setup UI] --> S[Rectifier service / serialized commands]
  S --> P[Pure Huawei codec]
  P --> T[TWAI transport]
  T <-->|CAN frames| R[Rectifier]
  S --> C[Timestamped telemetry cache]
  HTTP --> C
  S --> N[Validated NVS configuration]
  HTTP --> N
  W[Wi-Fi lifecycle] --> HTTP
  W --> S
```

Only rectifier service may schedule CAN TX. Interrupt callbacks enqueue copied RX frames using bounded buffers; no parsing, blocking, heap allocation or logging in ISR. Ensure TX buffers remain valid for asynchronous driver completion; do not queue stack pointers with short lifetime. Use monotonic time and bounded queues. Synchronize shared state; HTTP cannot block CAN polling. Release cancels/drains pending TX and disables further transmissions, including retransmission/ACK activity as appropriate. Do not allow status polling to defeat deliberate release.

## Milestones and acceptance gates

### M0 — scaffold and build
- Pin SDK version, C5 target and flash/PSRAM config; basic serial logging and boot self-test. Provide setup/build/flash commands; use `idf.py set-target esp32c5`, `idf.py build`, `idf.py -p PORT flash monitor` once SDK is configured.
- Build with warnings reviewed; no secrets committed, no writes to rectifier. CI compile and host tests where feasible.

### M1 — pure protocol and CAN diagnostics
- Implement protocol codec per reference, validate frame length, flags, IDs, numeric range, conversion and errors. Golden tests including invalid DLC, RTR/FD, unknown selector, NaN/Inf, overflow, factor 20/30, offline selectors, late/mismatched ACK.
- Implement TWAI node with configurable pins, normal/listen-only mode and recovery. Hardware gate: verify 5 V rail under peak Wi-Fi, module temperature, CAN reference and termination, receive unsolicited frames. Capture actual logs and compare known IDs.

### M2 — read-only service and network
- Implement local polling, per-field cache, timestamps and status counters; fake transport tests for missing/out-of-order frames, stale data and reconnect. Wi-Fi station provisioning, reconnect with bounded backoff; no hardcoded secrets.
- Implement GET /status and /telemetry. Acceptance: compare PSU readings with meter; telemetry stays current while client disconnected (hold policy), stale data never presented as valid, no commands besides polling.

### M3 — setup and commissioning
- Implement versioned validated NVS, local arming, authenticated configuration page and API. No default numeric setpoints. Preserve path records owner-reported values without any NV CAN frames.
- Implement calibrated current factor, controlled test mode and NV programming with explicit confirmation, individual ACK results and partial-failure state. Implement release/rearm and persistent release latch. Implement physical verification workflow per COMMISSIONING.md.
- Acceptance: simulated partial failure, wrong ACK, expiry, corrupt config, reboot and unauthorized calls cannot silently write. Bench: verify owner's existing settings without modifying them; demonstrate timeout and power-cycle fallback and record values locally. Do not expose owner measurements publicly without permission.

### M4 — online writes and fault handling
- Add bounded volatile voltage/current PUT endpoints, serialized TX/ACK; reject stale/offline states and uncommissioned writes. Require calibration and actual configured limits; no automatic retries/replay. Distinguish accepted setpoint from actual measured output. Implement control policy/lease only after owner review of semantics.
- Bench: safe rated load; compare voltage and actual current limit, verify both ACK and measurements, test Wi-Fi loss separately from CAN loss; demonstrate release and explicit rearm. Test MCU reboot, PSU power-cycle, bus-off, disconnected CAN, duplicate/late ACK, invalid input, no client, lease expiry and release latch. Ensure no periodic NV writes.

### M5 — integration and release
- Minimal remote ESP32 client example: authenticated GET, PUT, parse null/stale fields, handle timeouts without blind retries. Verify with actual existing application when details available.
- Endurance test under Wi-Fi load and realistic enclosure temperature. Record rail min/max, brownouts, bus errors, reboot/recovery, actual fallback timeout and test evidence. Update hardware and API docs with validated results.

## Open decisions / owner inputs

- Actual fallback voltage/current values: already configured, not supplied; preserve and verify rather than guessing.
- Approved operating voltage/current/power limits and load type; calibrated current factor; exact CAN timeout.
- Hold last setpoint vs release on client loss, lease interval, startup/rearm behavior for actual load. Provisional hold policy is not a safety assertion.
- Exact board revision/pin availability, module header markings, CAN termination/common-mode compatibility, converter thermal and transient margin.
- SDK version/build workflow preferences and existing remote app integration details. ESP-IDF is a proposal, not previously mandated.

## Definition of done

Firmware builds reproducibly for ESP32-C5, protocol/validation tests pass, actual hardware and fallback behavior documented with measurements, setup and runtime endpoints authenticated, NV writes deliberate and verified, no uncommanded setpoints, remote client integration demonstrated. Keep README status truthful and never mark hardware validation complete without evidence.
