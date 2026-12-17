# Hardware

The gateway is built from off-the-shelf modules and is powered from the rectifier's own DC
output. The reference build below has been in service on an R4850G2 since 2026-12-16.

## Bill of materials

| Component | Part | Price |
|---|---|---:|
| MCU | [Waveshare ESP32-C5-WIFI6-KIT N16R8](https://docs.waveshare.com/ESP32-C5-WIFI6-KIT), 16 MB flash, 8 MB PSRAM | — |
| CAN transceiver | OKALE SN65HVD230 3.3 V module, screw terminals | €7.99 |
| Buck converter | LAOMAO XL7015 module, 5–80 V input | €6.67 |
| Bulk capacitor | QUARKZMAN 470 µF / 16 V radial electrolytic (from a 15-pack) | €5.06 |
| Rectifier | Huawei R4850G2 | — |

The purchased parts came to €19.72 (Amazon.nl, December 2026). Also required: a mating connector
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
| Huawei DC + | Fuse, then XL7015 IN+ |
| Huawei DC − | XL7015 IN− |
| XL7015 OUT+ (set to 5.10 V) | ESP32 5V, capacitor + |
| XL7015 OUT− | ESP32 GND, capacitor − |
| ESP32 3V3 / GND | CAN module VCC / GND |
| ESP32 GPIO4 | CAN module TXD |
| ESP32 GPIO5 | CAN module RXD |
| CAN module CANH / CANL | Rectifier CAN-H / CAN-L |

The pins are configured in `esphome/huawei-gateway.yaml` (`can_tx_pin`, `can_rx_pin`).

## Assembly notes

- Set the buck converter to 5.10 V with a meter **before** connecting the board. Fit the 470 µF
  capacitor on the 5 V side only.
- The SN65HVD230 module runs from the board's 3.3 V rail. Never apply 5 V to its VCC or to the
  board's 3V3 pin, and never connect the rectifier's 48 V to the ESP32.
- Power and CAN are not isolated: the gateway's ground is the rectifier's DC negative.
- Do not power the board from USB and the buck converter at the same time. Disconnect the buck
  converter before flashing over USB.
- Because the gateway runs from the rectifier output, it is off whenever that output is off.
- The rectifier connector pinout is documented in the
  [beyondlogic R4850G2 review](https://www.beyondlogic.org/review-huawei-r4850g2-power-supply-53-5vdc-3kw/).

Datasheets: [Waveshare board](https://docs.waveshare.com/ESP32-C5-WIFI6-KIT),
[SN65HVD230](https://www.ti.com/lit/ds/symlink/sn65hvd230.pdf),
[XL7015](https://www.xlsemi.com/datasheet/XL7015-EN.pdf).
