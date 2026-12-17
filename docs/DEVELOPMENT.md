# Development

The firmware is built on **ESPHome 2026.12.0** (ESP-IDF 6.1 framework) with one local external
component, `huawei_r4850`. ESPHome provides Wi-Fi, OTA, the web server, the native API and flash
preferences; the component adds the CAN transport, the rectifier logic, the REST API and the UI.

## Project layout

```text
build.sh                         build / check / test / ota / logs
VERSION                          project version (tools/bump_version.py keeps the copies equal)
esphome/huawei-gateway.yaml      device config: board, pins, Wi-Fi, OTA, web server, CAN, entities
esphome/secrets.example.yaml     template; copy to esphome/secrets.yaml (git-ignored)
esphome/components/huawei_r4850/
  protocol.h                     pure codec: IDs, frame validation, telemetry, info, settings encode (48.0 V cap), ACK
  controller.h/.cpp              pure service: polling, reads, settings and power commands, hold-off, over-voltage protection, counters
  json_body.h                    pure parser for the flat JSON request bodies
  twai_transport.h/.cpp          ESP-IDF 6.1 TWAI node API (esp_twai.h): ISR -> queue, listen-only / normal, bus-off recovery
  huawei_r4850.h/.cpp            ESPHome glue: mutex, flash preferences, entities, REST API
  __init__.py, sensor.py, ...    ESPHome codegen and config schema
web/gateway-ui.js                dashboard, served as /0.js by web_server (js_include)
tests/                           host tests for protocol.h, controller.cpp and json_body.h
```

`protocol.h`, `controller.*` and `json_body.h` include no ESPHome or ESP-IDF headers and are
tested on the host. Only the controller schedules CAN transmissions: at most one frame per loop
pass, at least 30 ms apart.

Threading model:
- The TWAI receive ISR copies frames into a 128-entry FreeRTOS queue.
- The main loop drains the queue into the controller.
- REST handlers run in the httpd task. A mutex serialises their access to the controller.
- A settings request blocks its own httpd task until the ACK arrives, never the main loop.

ESPHome's built-in `esp32_can` is not used because it depends on the legacy `driver/twai.h`,
which ESP-IDF 6.1 does not provide for the ESP32-C5.

## Setup

```bash
python3.12 -m venv venv
venv/bin/pip install esphome==2026.12.0
cp esphome/secrets.example.yaml esphome/secrets.yaml    # fill in Wi-Fi and passwords
git config core.hooksPath .githooks                     # version-bump + host-test check on commit
```

## Commands

```bash
./build.sh test         # host tests only (g++ -std=c++17, -Werror, ASan/UBSan)
./build.sh check        # host tests + test compile with secrets.example.yaml (nothing kept)
./build.sh              # host tests + real build -> firmware/huawei-gateway-v<VERSION>.{factory,ota}.bin
./build.sh ota [HOST]   # OTA over Wi-Fi; HOST defaults to $GATEWAY_HOST, then huawei-gateway.local
./build.sh logs [HOST]  # follow the device log over Wi-Fi
```

`firmware/` is git-ignored: the images contain the Wi-Fi, OTA and API passwords.

## First flash (factory image over USB)

1. `./build.sh` → `firmware/huawei-gateway-v<VERSION>.factory.bin`.
2. Disconnect the buck converter from the board and connect the board by USB-C.
3. Open https://web.esphome.io in Chrome or Edge, click **Connect**, choose the serial port, then
   **Install** and select the `.factory.bin`. If the port does not connect, hold BOOT while
   pressing RESET.
4. After rebooting, the gateway joins the Wi-Fi network from `secrets.yaml`. If that fails, it
   starts the `Huawei-Gateway` hotspot (password `ap_password`) after 60 s, with a captive portal
   for entering new Wi-Fi credentials.
5. Open `http://huawei-gateway.local/` (or the gateway's IP address). There is no login.
   Continue with [Commissioning](COMMISSIONING.md) for the first bring-up.

## Updates

```bash
python3 tools/bump_version.py [patch|minor|X.Y.Z]
./build.sh ota huawei-gateway.local
```

`build.sh ota` waits until `/api/v1/status` reports the new version. The UI footer shows the
firmware and UI versions and the ESP32 uptime.

## Versioning

Every code change bumps the version. The pre-commit hook rejects a code commit without a bump,
with mismatched version copies, or with failing host tests; documentation-only commits are
exempt. Releases are tagged `v<VERSION>`.
