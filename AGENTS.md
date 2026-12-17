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
- Over-voltage protection is the only automatic action. The first output reading above 48.8 V
  this boot, while polling, writes 48.0 V online, then offline (through `encode_setting()`, 48.0 V
  only, no retries); the output must read 48.5 V or less within 3 s of the detection. Anything
  else (a refused, missing or unknown ACK, the output staying high, a second over-voltage, one
  seen during the hold-off) sends power off (01 31 = 01) at once, with one resend if it is not
  acknowledged. If that is not acknowledged or the output does not fall within 5 s, the gateway
  goes silent until reboot. Never make it write anything else, never send power on by itself.
- Never write OVP (01 02) or any register other than 01 00, 01 01, 01 03 and 01 04, plus the
  power commands: 01 31 = 01 (power off) and 01 31 = 00 (power on), each only on my confirmed
  request; power off also from the over-voltage protection. Never send standby (01 32).
- Current is raw = A × 20 (r4850.c). I verified it on my unit, and it is the conservative choice.
  Do not change the factor without asking me.
- Online mode keeps the voltage the rectifier is running at when a controller starts talking to
  it. On a running unit that is the stored offline value (I measured 48.11 V before and after).
  At power-up my unit runs at 46 V for a few seconds; a controller that talks to it then holds
  it at 46 V. The start-up hold-off keeps the gateway silent until that is over: keep it. A
  rectifier with factory settings runs at 53.5 V.
- The over-voltage protection (48.8 V) is a last line of defence, not protection. A rectifier with
  factory settings is at 53.5 V before the gateway can do anything (about 25 s after mains-on):
  nothing but the gateway may be connected to a unit that has not been set to 48.0 V.
- If unsure whether something could raise the voltage: stop and ask me.

## How the project works

- ESPHome 2026.12.0 plus the local `huawei_r4850` component ([DEVELOPMENT.md](docs/DEVELOPMENT.md)).
- Pure logic lives in `protocol.h`, `controller.*` and `json_body.h`, host-tested by
  `tests/run.sh`. Keep the transport, the service logic and the ESPHome glue separate.
- Bump the version on every code change (`python3 tools/bump_version.py`). Keep docs current
  with the code: no plans or guesses, only what exists and what was measured.
- The gateway polls whenever it runs, after the start-up hold-off; there is no release and no
  stored trip. A timeout is an unknown outcome, never a success. No blind retries (the only
  resend is the over-voltage power off). No raw CAN endpoint.
- Never commit secrets (`esphome/secrets.yaml`, `firmware/`). Never publish firmware images:
  they contain the passwords.
- Never send CAN commands or run a hardware test on my rectifier unless I ask for it.
- No Co-Authored-By lines or any AI attribution in commits, PRs, releases or files.
