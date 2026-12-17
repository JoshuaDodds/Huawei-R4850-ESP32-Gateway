# Rules for contributors and coding agents

## Hard rule: 48 V cap

The rectifier this firmware runs on powers expensive equipment with a **50 V absolute maximum
input**. The output must **never** exceed 48–49 V. The stored (offline) voltage is 48 V. Check
every change against this before writing, building or flashing:

- `proto::HARD_MAX_VOLTAGE_V` (48.0 V) is a compile-time ceiling in `encode_setting()` and covers
  both the online **and** the offline voltage. Never raise it, never make it configurable, and
  never add a path around `encode_setting()`.
- Settings are written only on an explicit, confirmed user request (UI or API), and always as a
  pair: offline first, then the same online value. Never at start-up, periodically or as a
  replay. The only voltage that can be written is 48.0 V.
- Over-voltage protection is the only automatic action. The first output reading above 48.8 V in
  a boot, while polling, writes 48.0 V online, then offline (through `encode_setting()`, 48.0 V
  only, no retries). The output must then read 48.5 V or less within 3 s of the detection.
  Anything else (a refused, missing or unknown ACK, the output staying high, a second
  over-voltage, or one seen during the hold-off) sends power off (01 31 = 01) immediately, with
  one resend if it is not acknowledged. If that is not acknowledged either, or the output does
  not fall within 5 s, the gateway goes silent until reboot. The protection must never write
  anything else and must never send power on.
- Never write OVP (01 02) or any register other than 01 00, 01 01, 01 03 and 01 04, plus the
  power commands 01 31 = 01 (power off) and 01 31 = 00 (power on). Both power commands require a
  confirmed user request; power off is also sent by the over-voltage protection. Never send
  standby (01 32).
- Current is encoded as raw = A × 20 (as in r4850.c). The factor was verified on the target
  rectifier and is the conservative choice. Do not change it without the maintainer's approval.
- Online mode keeps the voltage the rectifier is running at when a controller starts talking to
  it. On a running unit that is the stored offline value (measured: 48.11 V before and after).
  At power-up the rectifier runs at 46 V for a few seconds, and a controller that talks to it
  during that window holds it at 46 V. The start-up hold-off keeps the gateway silent until that
  window has passed: do not remove it. A rectifier with factory settings runs at 53.5 V.
- The over-voltage protection (48.8 V) is a last line of defence, not a substitute for correct
  setup. A rectifier with factory settings is at 53.5 V before the gateway can act (about 25 s
  after mains-on), so nothing but the gateway may be connected to a unit that has not been set
  to 48.0 V.
- If there is any doubt whether a change could raise the output voltage, stop and ask the
  maintainer.

## Project conventions

- ESPHome 2026.12.0 plus the local `huawei_r4850` component (see [DEVELOPMENT.md](docs/DEVELOPMENT.md)).
- Pure logic lives in `protocol.h`, `controller.*` and `json_body.h` and is host-tested by
  `tests/run.sh`. Keep the transport, the service logic and the ESPHome glue separate.
- Bump the version on every code change (`python3 tools/bump_version.py`).
- Keep the documentation in sync with the code. Document what exists and what was measured;
  no roadmaps or speculation.
- Documentation and release notes use a neutral, professional technical voice for engineers and
  hobbyists alike. No diary-style first person.
- The gateway polls whenever it runs, after the start-up hold-off; there is no release mode and
  no stored trip. A timeout is an unknown outcome, never a success. No blind retries (the only
  resend is the over-voltage power off). No raw CAN endpoint.
- Never commit secrets (`esphome/secrets.yaml`, `firmware/`). Never publish firmware images:
  they embed the credentials.
- Never send CAN commands to the maintainer's rectifier or run hardware tests on it unless the
  maintainer asks for it.
- No Co-Authored-By lines or any AI attribution in commits, pull requests, releases or files.
