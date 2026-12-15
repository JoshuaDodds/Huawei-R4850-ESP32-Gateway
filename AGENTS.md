# Coding agent instructions

Read README and docs/HARDWARE.md, CAN-PROTOCOL.md, COMMISSIONING.md, API.md and IMPLEMENTATION-PLAN.md before implementation. They define the initial design baseline, not proven firmware.

Start with M0/M1 in the implementation plan. Work in reviewable increments. Use the existing repository license and preserve attribution of reused GPL code. Verify other source licenses before reuse. No code has yet been imported.

- Target the Waveshare ESP32-C5 N16R8, not original ESP32; use supported native TWAI API and classical extended 125 kbit/s frames. GPIO4/5 proposed and configurable.
- Keep pure protocol logic, transport, service, network and configuration separate. Use fake transport and host tests; document exact build/test commands and actual outcomes.
- The owner's Huawei already has safe non-volatile fallback values. **Do not overwrite them automatically or choose values for the owner.** New users need an explicit preserve/program/test/verify setup flow. No NVM writes at startup, periodic NV writes, automatic setpoint replay or raw CAN endpoint.
- Block normal write commands until limits, calibration and fallback verification are established. Commissioning test writes require local enable and independent bench protection. Treat timeouts as unknown outcomes, not successful writes. No blind retries.
- Distinguish Wi-Fi loss, CAN loss, deliberate release and PSU power loss. Deliberate release must actually stop all CAN transmissions; no hidden keepalive. Preserve release latch and require explicit rearm. Do not claim software alone ensures load safety.
- Do not commit credentials, private deployment data or fabricated test results. Confirm source/datasheet details and flag unresolved hardware assumptions. Never send live CAN commands or perform a hardware test unless owner explicitly directs and provides safe test environment.
- Prefer simple, maintainable implementation. Defer OTA, MQTT, CAN-FD, multi-rectifier addressing and advanced UI until core acceptance criteria are met.
