# Hardware

My gateway is built from these parts and powered from the rectifier's own DC output. It has been
running on my R4850G2 since 2026-12-16.

## Parts

| Component | Part | Price |
|---|---|---:|
| MCU | [Waveshare ESP32-C5-WIFI6-KIT N16R8](https://docs.waveshare.com/ESP32-C5-WIFI6-KIT), 16 MB flash, 8 MB PSRAM | already owned |
| CAN transceiver | OKALE SN65HVD230 3.3 V module, screw terminals | €7.99 |
| Buck converter | LAOMAO XL7015 module, 5–80 V in | €6.67 |
| Bulk capacitor | QUARKZMAN 470 µF / 16 V radial electrolytic (one of a 15-pack) | €5.06 |
| Rectifier | Huawei R4850G2 | already owned |

Total for the purchased parts: €19.72 (Amazon.nl, 2026-12-15). Also needed: a mating connector
for the rectifier, an insulated enclosure, a short twisted pair for CAN, and a DC-rated fuse in
the buck converter's input.

## Wiring

![Wiring diagram](wiring.svg)

```text
 Huawei DC OUT+ -- DC fuse -- XL7015 IN+
 Huawei DC OUT- -------------- XL7015 IN-

 XL7015 OUT+ (5.10 V) ---+---- ESP32 5V
                         |
                      +  | 470 µF / 16 V
                      -  |
 XL7015 OUT- (GND) ------+---- ESP32 GND ---- SN65HVD230 GND

 ESP32 3V3 ------------------- SN65HVD230 VCC
 ESP32 GPIO4 (TWAI TX) ------> SN65HVD230 TXD
 ESP32 GPIO5 (TWAI RX) <------ SN65HVD230 RXD

 Huawei CAN-H ---------------- SN65HVD230 CANH   (twisted pair)
 Huawei CAN-L ---------------- SN65HVD230 CANL
```

| From | To |
|---|---|
| Huawei DC + | fuse, then XL7015 IN+ |
| Huawei DC − | XL7015 IN− |
| XL7015 OUT+ (set to 5.10 V) | ESP32 5V, capacitor + |
| XL7015 OUT− | ESP32 GND, capacitor − |
| ESP32 3V3 / GND | CAN module VCC / GND |
| ESP32 GPIO4 | CAN module TXD |
| ESP32 GPIO5 | CAN module RXD |
| CAN module CANH / CANL | rectifier CAN-H / CAN-L |

The pins are set in `esphome/huawei-gateway.yaml` (`can_tx_pin`, `can_rx_pin`).

## Notes from building it

- I set the buck converter to 5.10 V with a meter **before** connecting the board, and fitted the
  470 µF capacitor on the 5 V side only.
- The SN65HVD230 module runs from the board's 3.3 V. Never put 5 V on its VCC or on the board's
  3V3 pin, and never connect the rectifier's 48 V to the ESP32.
- Power and CAN are not isolated: the gateway's ground is the rectifier's DC negative.
- I don't power the board from USB and the buck converter at the same time. For a USB flash I
  disconnect the buck converter.
- The gateway runs from the rectifier output, so it is off whenever the rectifier output is off.
- Pinout of the rectifier connector:
  [beyondlogic R4850G2 review](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/).

Datasheets: [Waveshare board](https://docs.waveshare.com/ESP32-C5-WIFI6-KIT),
[SN65HVD230](https://www.ti.com/lit/ds/symlink/sn65hvd230.pdf),
[XL7015](https://www.xlsemi.com/datasheet/XL7015-EN.pdf).
