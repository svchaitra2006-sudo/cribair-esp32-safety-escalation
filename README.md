# CribAir - Closed-Room Infant Air Safety & Autonomous Escalation System

An offline-first ESP32 prototype (validated in Wokwi) that monitors closed-room environmental risks beyond temperature - combining Heat Index, simulated CO2/stale-air buildup, and smoke/gas readings - with dynamic adjacent-zone comparison and non-blocking SMS-to-call escalation.

> **Disclaimer:** Prototype simulation only. Hobby gas sensors and simulated inputs are not certified life-safety replacements for commercial smoke or CO detectors.

## Live Simulation
- **Wokwi Project:** *(paste your saved Wokwi link here)*

## Hardware / Simulation Mapping
| Role | Wokwi Component | ESP32 Pin | Production Equivalent |
| :--- | :--- | :--- | :--- |
| Temp & Humidity | DHT22 | GPIO19 | SHT40 / BME680 |
| Smoke / LPG / Gas | MQ-2 (`AOUT`) | GPIO34 (ADC1) | Calibrated electrochemical/photoelectric sensor |
| Stale Air / CO2 | Potentiometer 1 | GPIO35 (ADC1) | Sensirion SCD41 (NDIR CO2) |
| Adjacent Room | Potentiometer 2 | GPIO32 (ADC1) | Peer ESP32 node over ESP-NOW |
| Local Display | SSD1306 OLED (`0x3c`) | GPIO21/22 (I2C) | SSD1306 OLED |
| Escalation Modem | Serial Monitor UART mock | TX/RX | SIMCom A7670C (4G VoLTE, dedicated 4 V supply) |
| Guardian ACK | Pushbutton (`INPUT_PULLUP`) | GPIO4 | SMS reply `OK` / physical button |

## Current Milestone
- [x] Stage 1: Wokwi schematic + non-blocking sensor & I/O verification
- [ ] Stage 2: Composite risk scoring + dynamic safe-zone ranking + SSD1306 OLED UI
- [ ] Stage 3: Non-blocking `SMS -> Timeout -> Voice Call` AT-command state machine + demo screenshots