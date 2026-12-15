# Huawei-R4850-ESP32-Gateway

ESP32-based Wi-Fi to CAN gateway for the Huawei R4850G2 rectifier, providing remote telemetry, voltage adjustment, current-limit control and offline fallback commissioning via a REST API.

**Status:** planning / hardware ordered. No firmware or hardware validation yet.

```mermaid
flowchart LR
    A[Existing ESP32-C5 application] <-->|Wi-Fi / HTTP JSON| B[Gateway ESP32-C5]
    B <-->|TWAI| C[SN65HVD230]
    C <-->|125 kbit/s classical CAN| D[Huawei R4850G2]
    D -->|Fused DC output| E[XL7015 5 V buck]
    E -->|5 V| B
```

The gateway owns the Huawei protocol and polls locally. The remote ESP32 application reads cached engineering-unit telemetry and sends validated setpoints; it does not need a CAN controller or a copy of the Huawei protocol. No cloud, MQTT broker or separate server required.

## Documentation

- [Hardware, shopping list, wiring and quick start](docs/HARDWARE.md)
- [Huawei CAN protocol and test vectors](docs/CAN-PROTOCOL.md)
- [Commissioning, configuration and non-volatile fallback](docs/COMMISSIONING.md)
- [REST API contract](docs/API.md)
- [Implementation plan and acceptance tests](docs/IMPLEMENTATION-PLAN.md)
- [Coding agent instructions](AGENTS.md)

## Project baseline

Waveshare ESP32-C5-WIFI6-KIT N16R8, SN65HVD230 3.3 V transceiver, XL7015 buck adjusted to 5 V, 470 µF / 16 V output capacitor. Purchased parts subtotal €19.72, excluding board and PSU. The rectifier is a nominal 53.5 V, up-to-3 kW unit; intended operating voltage/current are load dependent.

Existing owner's PSU already has safe non-volatile fallback values. Preserve them unless explicitly commissioned to change. New users must establish and physically verify suitable fallback values before remote control. Wi-Fi loss is not CAN loss; see commissioning guide.

## License and credits

Retain the repository's existing GPL-3.0 LICENSE. Protocol reference: [JoshuaDodds/Huawei_R4850G2_CAN](https://github.com/JoshuaDodds/Huawei_R4850G2_CAN), fork of Craig Peacock's GPL-3.0 utility. [BotoX/huawei-r48xx-esp32](https://github.com/BotoX/huawei-r48xx-esp32) is an additional reference; verify licensing before copying any code. No upstream firmware is bundled in this documentation package.
