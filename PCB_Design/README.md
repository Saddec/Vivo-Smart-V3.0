# Vivo Smart V3.0 — Production PCB Design (Rev 6.0 Wired Ethernet Edition)

4-Layer FR4 (`164 × 98 mm`, `1.6 mm`, `1 oz`, ENIG) hardware design for the **Vivo Smart V3.0** ESP32-S3 Smart Home & Prayer Controller, verified with **KiCad 10 (`DRC = 0 violations`, `0 unconnected nets`, `ERC = 0 errors`)**.

![Vivo Smart V3.0 3D Hero Render](VivoSmart_V3_3D_Hero.png)

## Hardware Highlights (Rev 6.0)
- **MCU:** `ESP32-S3-WROOM-1-N16R8` (16 MB Flash, 8 MB Octal PSRAM, 4-layer RF antenna keep-out)
- **Wired 10/100 Ethernet (Dedicated SPI3):** `WIZnet W5500` (`LQFP-48`) + `25.000 MHz` crystal + `HanRun HR911105A` RJ45 MagJack (`GPIO38=MOSI`, `GPIO39=SCK`, `GPIO40=MISO`, `GPIO41=CS`, `GPIO42=INT`, `GPIO2=RST`) — zero bus contention with MicroSD
- **Dual-Stage Power (`12V DC → 5V/3A → 3.3V/2A`):** `PTC 2A` + `SMBJ15A` TVS + `TPS54302` (`5V`, floating `EN` per TI datasheet) + `SY8089A` (`3.3V`) + `SS34` USB VBUS OR-ing diode
- **USB-C & Programming:** `GCT USB4105-GF-A` 16-pin USB-C + `USBLC6-2SC6` ESD + `CH340K` (`3.3V` native) auto-reset + `J11` 6-pin `2.54 mm` UART0 header (`3V3, GND, TX0, RX0, EN, IO0`)
- **Controls & Indicators:** `SW1` (RESET), `SW2` (BOOT), `SW3` (USER / `GPIO21`), `D1` (`WS2812B` RGB on `GPIO48`), + 7× `0805` status LEDs (`+3V3`, `+5V`, `K1..K3`, `PWM4..5`) + 2× RJ45 Link/Act LEDs
- **High-Power Outputs:** 3× `SRD-05VDC-SL-C` 220V/10A opto-isolated relays (`GPIO4/5/6`) with dual horizontal HV milled isolation slots & `1.80 mm` dual-layer AC traces + 2× `AOD4184A` 5 kHz PWM MOSFETs (`GPIO7/15`)
- **Inputs:** 4× `PC817` opto-isolated active-LOW inputs (`GPIO8/9/14/47`) with `1.5 kΩ` limiters (5–24V)
- **Storage & Dual I2S Audio:** `Hirose DM3AT-SF-PEJM5` MicroSD (`FSPI GPIO10..13`) + `PCM5102APWR` stereo DAC (`CUI SJ1-3523N` 3.5 mm Line-Out) + `MAX98357A` 3W Class-D speaker amp (`I2S GPIO16/17/18`)

## Included Files
| File | Description |
| :--- | :--- |
| `VivoSmart_V3_Gerbers_JLCPCB.zip` | Ready-to-order 4-layer Gerbers + Excellon Drill (`18` files) |
| `VivoSmart_V3_BOM.csv` | Complete Bill of Materials (`167` footprints, MPN + LCSC part numbers) |
| `VivoSmart_V3_CPL.csv` | Pick-and-Place coordinates for SMT assembly |
| `VivoSmart_V3_Schematic.pdf` | Full A1 production schematic PDF (`ERC = 0`) |
| `VivoSmart_V3.kicad_pcb` / `.kicad_sch` / `.kicad_pro` | Native KiCad 10 project files |
| `VivoSmart_V3_3D.step` | Populated 3D STEP assembly (`174` 3D parts) |
| `VivoSmart_V3_3D_Hero.png` / `_Top_3D.png` / `_Bottom_3D.png` | Raytraced 3D renders |
| `generate_vivosmart_pcb.py` / `generate_vivosmart_sch.py` | Parametric KiCad 10 generator scripts |

## JLCPCB Fabrication Settings
- **Layers:** `4` (`F.Cu / In1.Cu GND / In2.Cu +3V3&+5V / B.Cu`)
- **Dimensions:** `164 × 98 mm`
- **Thickness:** `1.6 mm`, **Copper:** `1 oz`, **Finish:** `ENIG`
