# Huawei-R4850-ESP32-Gateway

A small Wi-Fi to CAN gateway for my Huawei R4850G2 rectifier. It runs on a Waveshare ESP32-C5
board with ESPHome. It polls the rectifier over CAN and serves a web dashboard plus a REST API on
my LAN. I use it to provision the rectifier's settings once, and other apps read real PSU data from
it. My iCharger monitor ([junsi-icharger-ctl](https://github.com/JoshuaDodds/junsi-icharger-ctl))
reads measured PSU current instead of estimating it.

**Status:** v0.8.0 runs on my rectifier. Working today:

- Telemetry once per second: input voltage, current, power, frequency and temperature; output
  voltage, current (fast and filtered), power, current limit in effect, Ah and Wh; efficiency,
  output temperature, operating hours and alarm bits.
- Rectifier identity, read over CAN: model, serial, firmware versions, manufacture date.
- Settings: the output current limit, and the voltage (fixed at 48.0 V). Each change writes the
  offline (stored) value and then the same online value, so the two never differ. Register 0x76
  reads back the limit in effect.
- Power off from the UI header or the API (01 31). The output stays off until I switch the
  mains off for about 30 s and on again.
- Start-up hold-off, over-voltage protection (correct to 48.0 V, else power off), CAN diagnostics.
- Mobile-first web UI in the same style as my iCharger monitor, OTA updates, ESPHome sensors.

> **48 V hard cap.** My rectifier powers equipment with a 50 V absolute maximum input. The
> firmware cannot encode any voltage above 48.0 V, online or offline. This is a compile-time
> constant, tested on the host. If the output reads above 48.8 V (a rectifier with factory
> settings, for example), the gateway writes 48.0 V online and offline and checks that the output
> is down within 3 s; otherwise it powers the rectifier off. See [AGENTS.md](AGENTS.md) and
> [commissioning](docs/COMMISSIONING.md).

```mermaid
flowchart LR
    A[Web UI / iCharger monitor / curl] <-->|Wi-Fi, HTTP JSON| B[ESP32-C5 gateway, ESPHome]
    B <-->|TWAI| C[SN65HVD230]
    C <-->|125 kbit/s CAN, extended IDs| D[Huawei R4850G2]
    D -->|Fused DC output| E[XL7015 buck, 5.1 V]
    E -->|5 V| B
```

The gateway speaks the Huawei protocol and polls the rectifier locally. Clients only see JSON in
engineering units: no CAN, no cloud, no broker.

## Documentation

- [Hardware, parts and wiring](docs/HARDWARE.md)
- [Development: build, first flash, OTA](docs/DEVELOPMENT.md)
- [Commissioning and measured results](docs/COMMISSIONING.md)
- [REST API](docs/API.md)
- [Huawei CAN protocol as implemented](docs/CAN-PROTOCOL.md)
- [Rules for coding agents](AGENTS.md)

## Quick start

```bash
python3.12 -m venv venv && venv/bin/pip install esphome==2026.12.0
cp esphome/secrets.example.yaml esphome/secrets.yaml   # Wi-Fi and passwords
./build.sh                                             # tests + firmware/huawei-gateway-v<VERSION>.factory.bin
```

I flash the factory image once with [ESPHome Web](https://web.esphome.io). After that I update
over Wi-Fi with `./build.sh ota <host>`. See [DEVELOPMENT.md](docs/DEVELOPMENT.md). Firmware
images contain the Wi-Fi and API passwords from `secrets.yaml`, so releases ship source only:
build your own image.

## License and credits

GPL-3.0 (see [LICENSE](LICENSE)). Protocol facts come from:

- Craig Peacock's GPL-3.0 [r4850.c](https://github.com/craigpeacock/Huawei_R4850G2_CAN) (my fork:
  [JoshuaDodds/Huawei_R4850G2_CAN](https://github.com/JoshuaDodds/Huawei_R4850G2_CAN)).
- The MIT-licensed protocol notes in [patagonaa/huawei-r48xx](https://github.com/patagonaa/huawei-r48xx).
- The [beyondlogic.org R4850G2 review](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/).

The firmware is an independent implementation; no code from these projects is included.
