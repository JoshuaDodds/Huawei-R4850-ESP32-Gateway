# Hardware and quick start

Design only; not yet bench validated. Target a small, inexpensive gateway rather than an oversized accessory power supply.

## Shopping list

Amazon.nl order of 2026-12-15 (prices from supplied order screenshot, not live listings):

| Component | Selected part | Price |
|---|---|---:|
| MCU | [Waveshare ESP32-C5-WIFI6-KIT N16R8](https://docs.waveshare.com/ESP32-C5-WIFI6-KIT), 16 MB flash, 8 MB PSRAM | Already owned |
| CAN transceiver | OKALE [SN65HVD230 3.3 V module](https://www.amazon.nl/s?k=SN65HVD230), screw terminals | €7.99 |
| Buck converter | LAOMAO [XL7015 adjustable 5–80 V to 5–20 V module](https://www.amazon.nl/s?k=XL7015+LAOMAO) | €6.67 |
| Bulk capacitor | QUARKZMAN [470 µF 16 V radial electrolytic, 8 × 12 mm, 15-pack](https://www.amazon.nl/s?k=QUARKZMAN+470uF+16V) | €5.06 |
| Rectifier | Huawei R4850G2, 53.5 V nominal, up to 3 kW rated | Already owned |

**Purchased subtotal: €19.72**, excluding MCU, rectifier and shipping. Use one capacitor. Low ESR and temperature rating are not confirmed by the order; inspect markings. Amazon links are searches, not verified exact listings.

Additional necessities: proper rectifier mating connector/backplane, insulated enclosure, suitable wire, short twisted CAN pair, DC-rated branch fuse/holder (around 1 A candidate; check inrush, voltage and interrupt rating for available fault current), multimeter. A current-limited bench source and oscilloscope are recommended.

## Wiring diagram

![Logical wiring diagram](wiring.svg)

```mermaid
flowchart LR
  A[Remote ESP32-C5 application] <-->|Wi-Fi| B[Gateway ESP32-C5]
  B <-->|GPIO4 TX / GPIO5 RX| T[SN65HVD230]
  T <-->|CAN-H / CAN-L| P[Huawei R4850G2]
  P -->|Fused DC output| D[XL7015 set to 5 V]
  D -->|5 V and GND| B
  D --- C[470 µF / 16 V across 5 V]
  B -->|3.3 V and GND| T
```

Logical wiring, not a physical pinout:

```text
 Huawei DC OUT+ -- DC-rated fuse -- XL7015 IN+
 Huawei DC OUT- ------------------- XL7015 IN-

 XL7015 OUT+ (5.0 V) -----+-------- ESP32 5V
                           |
                        +  | 470 µF / 16 V
                        -  |
 XL7015 OUT- (GND) -------+-------- ESP32 GND
                                        |
                                        +--- SN65HVD230 GND

 ESP32 3V3 --------------------------- SN65HVD230 VCC
 ESP32 GPIO4 (TWAI TX) ---------------- SN65HVD230 CTX / TXD / D
 ESP32 GPIO5 (TWAI RX) <--------------- SN65HVD230 CRX / RXD / R

 Huawei CAN-H ------------------------ SN65HVD230 CANH
 Huawei CAN-L ------------------------ SN65HVD230 CANL
                twisted pair
```

| From | To |
|---|---|
| Huawei DC positive | Fused branch to XL7015 IN+ |
| Huawei DC negative | XL7015 IN− |
| XL7015 OUT+ | ESP32 5V, capacitor positive |
| XL7015 OUT− | ESP32 GND, capacitor negative |
| ESP32 3V3 | CAN module VCC |
| ESP32 GND | CAN module GND |
| ESP32 GPIO4 | CAN module transmit input |
| ESP32 GPIO5 | CAN module receive output |
| CAN module H/L | Matching rectifier H/L |

GPIO4/5 are proposed firmware defaults; verify actual board silkscreen and conflicts. Do not infer the order of the four CAN module header pins from the photograph. Never feed 5 V into the 3V3 pin or CAN module VCC.

Both modules are non-isolated: the gateway reference is tied to rectifier output negative. Verify CAN common-mode/reference compatibility with the actual Huawei connector and system grounding before connecting. Do not arbitrarily bond DC negative to earth or an assumed CAN ground. Use isolated CAN/power if reference compatibility cannot be established. Avoid simultaneous USB and buck power until backfeed and PC grounding are checked.

With power off, measure resistance between CAN-H and CAN-L. A conventional two-end terminated CAN bus has 120 Ω per end (about 60 Ω combined). Check existing module and rectifier/backplane termination before adding resistors. Keep wiring short.

## Power limits

- Rectifier default may be 53.5 V and adjustable to approximately 58.5 V; do not design only for intended 48–50 V.
- XL7015 0.8 A switch rating / advertised 7 W is not a guaranteed 5 V continuous output at this input. The [chip datasheet](https://www.xlsemi.com/datasheet/XL7015-EN.pdf) recommends 0.6 A at 48 V / 5 V. Validate actual module under peak Wi-Fi load and worst input/temperature. Check input capacitor voltage rating.
- Fit the polarized 470 µF on the 5 V side ONLY. Verify startup, overshoot, droop, thermal performance and stability with capacitor fitted. Do not assume it solves inadequate supply capacity.
- Output-powered gateway stops if PSU output is removed; independent auxiliary power is necessary for control while output is off.

## Quick start

1. De-energize and discharge the PSU. Identify DC and CAN pins using the [rectifier connector reference](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/). Use proper mating hardware; verify slot-detect requirements and polarity against the actual unit. Mains installation must be protected, earthed and enclosed; do not modify internal mains circuitry.
2. Test buck alone on a current-limited source at representative input. Adjust to 5.00 V with meter BEFORE connecting MCU. Check regulation at startup and load.
3. Switch off, fit bulk capacitor with correct polarity, connect MCU and transceiver logic power. Test MCU on USB separately, disconnect USB before applying buck power.
4. Confirm CAN module normal mode, ground/reference compatibility and termination; connect twisted CAN pair.
5. Start with no sensitive load and read-only firmware. Verify unsolicited frames at 125 kbit/s extended IDs and poll telemetry (normal CAN mode needed for TX/ACK; listen-only is passive). Compare voltage with a meter.
6. Commission offline fallback per [commissioning guide](COMMISSIONING.md) and verify timeout/power-cycle behavior before enabling writes.
7. Test bounded online writes with a rated test load and independent measurements. Verify CAN ACK and readback. Do not use valuable loads or batteries for initial calibration.

Sources: [Waveshare board](https://docs.waveshare.com/ESP32-C5-WIFI6-KIT), [TI transceiver](https://www.ti.com/lit/ds/symlink/sn65hvd230.pdf), [Huawei reference](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/).
