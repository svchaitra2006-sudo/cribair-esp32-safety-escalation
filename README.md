# CribAir - Closed-Room Infant Air Safety & Autonomous Escalation System

An offline-first ESP32 prototype (validated in Wokwi) that monitors closed-room environmental risks beyond raw temperature - combining Heat Index, rapid temperature rise, humidity extremes, simulated CO2/stale-air buildup, and adaptive smoke/gas detection - with dynamic adjacent-zone routing and a non-blocking SMS-to-call escalation state machine.

> **Disclaimer:** Prototype simulation only. Hobby gas sensors and simulated inputs are not certified life-safety replacements for commercial smoke or CO detectors.

## System Flow & Escalation State Machine

```mermaid
flowchart LR
    A["Sensors (DHT22, MQ-2, CO2 sim, Neighbor sim)"] --> B["Fault Guard & Risk Score (0-100)"]
    B -->|"Risk 0-21"| S["ST_SAFE (Green LED)"]
    B -->|"Risk 22-49"| W["ST_WARNING (Yellow LED)"]
    B -->|"Danger x2 reads"| SMS["ST_SMS_SENT (AT+CMGS + Safe Zone)"]
    SMS -->|"ACK button / key a"| ACK["ST_ACKNOWLEDGED"]
    SMS -->|"12s Timeout (60s real)"| CALL["ST_VOICE_CALL (ATD + Siren)"]
    CALL -->|"ACK / ATH"| ACK
    B -->|"DHT22 NaN x2"| FLT["ST_SENSOR_FAULT"]
```

## Key Engineering Features
- **Multi-hazard fusion (beyond temperature):** Combines temperature, humidity (Heat Index), 10-second temperature rate-of-rise (+3.0 C threshold), simulated CO2 (400-2500 ppm), and boot-calibrated MQ-2 delta readings into a `0-100` risk score so stuffy/stale air triggers alerts even at normal room temperature.
- **Adaptive MQ-2 baseline:** Averages 8 startup samples and scales `FUME` and `GAS` triggers dynamically to remaining 12-bit ADC headroom (avoiding false alarms on high boot baselines such as Wokwi's `3628/4095`).
- **Dynamic safe-zone routing:** Recommends the neighboring room (`HALLWAY`) while its temperature stays under `30.0 C`; falls back to `EXIT/BALCONY` if the adjacent zone becomes unsafe.
- **Closed-loop non-blocking escalation:** Runs `millis()`-based timers (no blocking `delay()` inside `loop()`) with software-debounced ACK cancellation (`GPIO4`, keyboard `a`) and mocked UART AT-command transitions (`AT+CMGF=1`, `AT+CMGS`, `ATD`, `ATH`).
- **Fault guarding & fixed buffers:** Two consecutive `NaN` reads from the DHT22 switch the system to `ST_SENSOR_FAULT` instead of reporting a room as safe, and telemetry formatting uses `snprintf` fixed `char` buffers.

## Hardware / Simulation Mapping

| Role | Wokwi Component | ESP32 Pin | Production Equivalent |
| :--- | :--- | :--- | :--- |
| Temp & Humidity | DHT22 | GPIO19 | SHT40 / BME680 |
| Smoke / LPG / Gas | MQ-2 (`AOUT`) | GPIO34 (ADC1) | Calibrated electrochemical/photoelectric sensor (via voltage divider) |
| Stale Air / CO2 | Potentiometer 1 | GPIO35 (ADC1) | Sensirion SCD41 (NDIR CO2) |
| Adjacent Room | Potentiometer 2 | GPIO32 (ADC1) | Peer ESP32 node over ESP-NOW |
| Local Display | SSD1306 OLED (`0x3c`) | GPIO21/22 (I2C) | SSD1306 OLED |
| Escalation Modem | Serial Monitor UART mock (`115200`) | TX/RX | SIMCom A7670C (4G VoLTE, dedicated 4 V supply) |
| Guardian ACK | Pushbutton (`INPUT_PULLUP`) | GPIO4 | SMS reply `OK` / physical silence button |
| Status Indicators | Green / Yellow / Red LEDs (220 ohm) + Buzzer | GPIO25 / 26 / 27 / 18 | On-node beacons |

## Firmware & Simulation Timing
- **Sampling interval:** 2000 ms (non-blocking `millis()`)
- **Debounce / confirmation:** 2 consecutive danger or safe reads; 50 ms button debounce
- **Escalation timeout:** 12 s demo timer (`ACK_TIMEOUT_MS = 12000`, representing 60 s for real deployment)
- **Libraries (`firmware/libraries.txt`):** `DHT sensor library for ESPx`, `Adafruit SSD1306`, `Adafruit GFX Library`

## Verified Simulation Output (v1.1)

**Normal Baseline (`ST_SAFE`)** - Boot calibrated cleanly (`MQ2: 3628(+0)`), green LED lit, OLED active, `R:0 NONE -> HALLWAY (18.0C)`.

![CribAir v1.1 Normal Safe State](results/01_safe.png)

## Current Milestone
- [x] Stage 1: Wokwi schematic + non-blocking sensor & I/O verification
- [x] Stage 2: CribAir v1.1 firmware (composite risk scoring, adaptive MQ-2 baseline, OLED dashboard, SMS-to-call AT-command FSM)
- [ ] Optional add-on: Live captures of `ST_SMS_SENT`, `ST_VOICE_CALL`, and `ST_ACKNOWLEDGED` states + saved Wokwi project link