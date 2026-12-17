# Huawei-R4850-ESP32-Gateway

ESPHome firmware that turns a Waveshare ESP32-C5 board into a Wi-Fi-to-CAN gateway for the
Huawei R4850G2 rectifier. The gateway polls the rectifier over CAN and serves a web dashboard and
a JSON REST API on the local network, so other applications can read real PSU data and provision
the rectifier's settings without talking CAN themselves.

It was built for a 48 V RC-charger supply and is used together with
[junsi-icharger-ctl](https://github.com/JoshuaDodds/junsi-icharger-ctl), which reads the measured
PSU current from it instead of estimating it.

**Status:** v0.8.1, in daily use on an R4850G2.

## Features

- **Telemetry once per second:** input voltage, current, power, frequency and temperature;
  output voltage, current (fast and filtered), power, current limit in effect, Ah and Wh;
  efficiency, output temperature, operating hours and alarm bits.
- **Rectifier identity** read over CAN: model, serial number, firmware versions, manufacture date.
- **Settings:** output current limit, and the output voltage (fixed at 48.0 V). Every change
  writes the offline (stored) value first, then the same online value, so the two never differ.
  Register 0x76 reads back the limit in effect.
- **Power off / on** from the UI header or the API (register 0x131). The output stays off until a
  mains power cycle of about 30 s.
- **Safety:** start-up hold-off, over-voltage protection (correct to 48.0 V, otherwise power off),
  CAN diagnostics.
- Mobile-first web UI, OTA updates, ESPHome sensors for Home Assistant.

> [!WARNING]
> **48 V hard cap.** The supply this firmware was written for powers equipment with a 50 V
> absolute maximum input. The firmware cannot encode any voltage above 48.0 V, online or offline:
> the limit is a compile-time constant, covered by host tests. If the output reads above 48.8 V
> (for example, a rectifier with factory settings at 53.5 V), the gateway writes 48.0 V online
> and offline and expects the output to be down within 3 s; otherwise it powers the rectifier
> off. Never connect equipment to a rectifier that has not been set to 48.0 V. See
> [AGENTS.md](AGENTS.md) and [Commissioning](docs/COMMISSIONING.md).

## Architecture

```mermaid
flowchart LR
    A[Web UI / client apps / curl] <-->|Wi-Fi, HTTP JSON| B[ESP32-C5 gateway, ESPHome]
    B <-->|TWAI| C[SN65HVD230]
    C <-->|125 kbit/s CAN, extended IDs| D[Huawei R4850G2]
    D -->|Fused DC output| E[XL7015 buck, 5.1 V]
    E -->|5 V| B
```

The gateway implements the Huawei CAN protocol locally. Clients only see JSON in engineering
units: no CAN access, no cloud, no message broker.

## Documentation

| Document | Contents |
|---|---|
| [Hardware](docs/HARDWARE.md) | Parts, wiring, assembly notes |
| [Development](docs/DEVELOPMENT.md) | Project layout, build, first flash, OTA, versioning |
| [Commissioning](docs/COMMISSIONING.md) | Rectifier behaviour, first bring-up, test log |
| [REST API](docs/API.md) | Endpoints, payloads, error codes |
| [CAN protocol](docs/CAN-PROTOCOL.md) | The Huawei protocol as implemented |
| [AGENTS.md](AGENTS.md) | Rules for contributors and coding agents |

## Quick start

```bash
python3.12 -m venv venv && venv/bin/pip install esphome==2026.12.0
cp esphome/secrets.example.yaml esphome/secrets.yaml   # Wi-Fi and passwords
./build.sh                                             # tests + firmware/huawei-gateway-v<VERSION>.factory.bin
```

Flash the factory image once over USB with [ESPHome Web](https://web.esphome.io), then update
over Wi-Fi with `./build.sh ota <host>`. Details are in [Development](docs/DEVELOPMENT.md).

Firmware images embed the Wi-Fi and API credentials from `secrets.yaml`, so releases ship source
only: build your own image.

## License and credits

GPL-3.0, see [LICENSE](LICENSE). Protocol details come from:

- Craig Peacock's GPL-3.0 [r4850.c](https://github.com/craigpeacock/Huawei_R4850G2_CAN)
  ([fork](https://github.com/JoshuaDodds/Huawei_R4850G2_CAN)).
- The MIT-licensed protocol notes in [patagonaa/huawei-r48xx](https://github.com/patagonaa/huawei-r48xx).
- The [beyondlogic.org R4850G2 review](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/).

The firmware is an independent implementation and contains no code from these projects.
