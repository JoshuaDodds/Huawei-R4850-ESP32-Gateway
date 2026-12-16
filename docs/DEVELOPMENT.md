# Development, build, flash and OTA

The firmware is **ESPHome 2026.12.0** (ESP-IDF 6.1 framework) with one local external component,
`huawei_r4850`. ESPHome provides Wi-Fi, OTA, the web server, the native API and flash
preferences. The component adds the CAN transport, the rectifier logic, the REST API and the UI.

## Layout

```text
build.sh                         build / check / test / ota / logs
VERSION                          project version (tools/bump_version.py keeps the copies equal)
esphome/huawei-gateway.yaml      device config: board, pins, Wi-Fi, OTA, web server, CAN, entities
esphome/secrets.example.yaml     template; copy to esphome/secrets.yaml (git-ignored)
esphome/components/huawei_r4850/
  protocol.h                     pure codec: IDs, frame validation, telemetry, info, settings encode (48.0 V cap), ACK
  controller.h/.cpp              pure service: polling, reads, settings commands, release latch, trip, counters
  json_body.h                    pure parser for the flat JSON request bodies
  twai_transport.h/.cpp          ESP-IDF 6.1 TWAI node API (esp_twai.h): ISR -> queue, listen-only / normal, bus-off recovery
  huawei_r4850.h/.cpp            ESPHome glue: mutex, flash preferences, entities, REST API
  __init__.py, sensor.py, ...    ESPHome codegen and config schema
web/gateway-ui.js                dashboard, served as /0.js by web_server (js_include)
tests/                           host tests for protocol.h, controller.cpp and json_body.h
```

`protocol.h`, `controller.*` and `json_body.h` include no ESPHome or ESP-IDF headers and are
tested on the host. Only the controller schedules CAN TX, at most one frame per loop pass, at
least 30 ms apart.

Threads:
- The TWAI receive ISR copies frames into a 128-entry FreeRTOS queue.
- The main loop drains the queue into the controller.
- REST handlers run in the httpd task. A mutex serialises their access to the controller.
- A settings request blocks its own httpd task until the ACK arrives, never the main loop.

ESPHome's own `esp32_can` is not used: it is built on the legacy `driver/twai.h`, which ESP-IDF
6.1 does not build for the ESP32-C5.

## Setup

```bash
python3.12 -m venv venv
venv/bin/pip install esphome==2026.12.0
cp esphome/secrets.example.yaml esphome/secrets.yaml    # then fill in Wi-Fi and passwords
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

`firmware/` is git-ignored: the images contain the Wi-Fi, OTA, API and web passwords.

## First flash (factory image, USB)

1. `./build.sh` → `firmware/huawei-gateway-v<VERSION>.factory.bin`.
2. Disconnect the buck converter from the board and connect the board by USB-C.
3. Open https://web.esphome.io in Chrome or Edge → **Connect** → choose the serial port →
   **Install** → select the `.factory.bin`. If the port does not connect, hold BOOT while
   pressing RESET.
4. After the reboot the gateway joins the Wi-Fi from `secrets.yaml`. If it can't, it starts the
   hotspot `Huawei-Gateway` (password `ap_password`) after 60 s, with a captive portal for new
   Wi-Fi credentials.
5. Open `http://huawei-gateway.local/` (or its IP) and log in with `web_username` /
   `web_password`. On first boot the gateway is released: see [COMMISSIONING.md](COMMISSIONING.md).

## Updates

```bash
python3 tools/bump_version.py [patch|minor|X.Y.Z]
./build.sh ota huawei-gateway.local
```

`build.sh ota` waits until `/api/v1/status` reports the new version. The UI footer shows the
firmware and UI versions and the ESP32 uptime.

## Versioning

Every code change bumps the version. The pre-commit hook refuses a code commit without a bump,
with mismatched copies, or with failing host tests. Docs-only commits are exempt. Releases are
tagged `v<VERSION>`.
