# Rules for coding agents

## HARD RULE: 48 V cap

My rectifier powers very expensive equipment with a **50 V absolute maximum input**. The output
must **never** exceed 48–49 V. My stored (offline) voltage is 48 V. Check every change against
this before writing, building or flashing:

- `proto::HARD_MAX_VOLTAGE_V` (48.0 V) is a compile-time ceiling in `encode_setting()`, covering
  online **and** offline voltage. Never raise it, never make it configurable, never add a path
  around `encode_setting()`.
- Settings are written only on an explicit, confirmed request from me (UI or API), and always as
  a pair: offline first, then the same online value. Never at startup, periodically, or as a
  replay. The only voltage that can be written is 48.0 V.
- Never write OVP (01 02) or any register other than 01 00, 01 01, 01 03 and 01 04, plus the
  experimental standby command: 01 32 with value 01 only (output off), on my confirmed request.
  Never send 01 32 00 (on). Test firmware only (`allow_emergency_test`): 01 31 = 01 (emergency
  shutdown) and 01 31 = 00 (its default), each on my confirmed request, never automatically.
- Current is raw = A × 20 (r4850.c). I verified it on my unit, and it is the conservative choice.
  Do not change the factor without asking me.
- Online mode keeps the voltage the rectifier is running at when a controller starts talking to
  it. On a running unit that is the stored offline value (I measured 48.11 V before and after).
  At power-up my unit runs at 46 V for a few seconds; a controller that talks to it then holds
  it at 46 V. The start-up hold-off keeps the gateway silent until that is over: keep it. A
  rectifier with factory settings runs at 53.5 V.
- The over-voltage trip (48.8 V) is a last line of defence, not protection.
- If unsure whether something could raise the voltage: stop and ask me.

## How the project works

- ESPHome 2026.12.0 plus the local `huawei_r4850` component ([DEVELOPMENT.md](docs/DEVELOPMENT.md)).
- Pure logic lives in `protocol.h`, `controller.*` and `json_body.h`, host-tested by
  `tests/run.sh`. Keep the transport, the service logic and the ESPHome glue separate.
- Bump the version on every code change (`python3 tools/bump_version.py`). Keep docs current
  with the code: no plans or guesses, only what exists and what was measured.
- Release must stop every CAN transmission (listen-only, no keepalive), and the latch persists
  until an explicit rearm. A timeout is an unknown outcome, never a success. No blind retries.
  No raw CAN endpoint.
- Never commit secrets (`esphome/secrets.yaml`, `firmware/`). Never publish firmware images:
  they contain the passwords.
- Never send CAN commands or run a hardware test on my rectifier unless I ask for it.
- No Co-Authored-By lines or any AI attribution in commits, PRs, releases or files.
