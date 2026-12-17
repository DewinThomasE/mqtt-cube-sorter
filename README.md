# ESP32 MQTT Cube Sorting System

An automated, dual-conveyor cube sorting system controlled by an **ESP32**. It classifies objects by color (**Red** vs. **Yellow**) and height (**Big** vs. **Small**), aligns a secondary 3-box conveyor to the matching bin, and reports live telemetry over **MQTT** to a **Python Tkinter** desktop dashboard.

---

## Features
- **Color & Height Classification:** Detects Red vs. Yellow using a **TCS3200** sensor and measures object height with an **HC-SR04** ultrasonic sensor.
- **Dual-Conveyor Control:** Drives two DC motor pairs from a single **L298N** motor driver with PWM speed control (`ENA` / `ENB`).
- **3-Box Sorting Allocation:**
  - **Box 1:** `RED_BIG`
  - **Box 2:** `RED_SMALL`
  - **Box 3:** `YELLOW_BIG`
- **MQTT Telemetry & Remote Control:** Real-time JSON status updates and remote commands (`AUTO_ON`, `AUTO_OFF`, `CYCLE`, `STOP`, and manual jog controls).
- **Tkinter Desktop Dashboard:** Displays live state, detected cube class, measured height, target/aligned box, and an event log.

---

## Hardware Components
- **Microcontroller:** ESP32 DevKit
- **Motor Driver:** L298N (single driver controlling 4 DC motors in 2 pairs)
- **Color Sensor:** TCS3200
- **Distance Sensor:** HC-SR04 ultrasonic sensor (with 1k / 2k voltage divider on `ECHO`)
- **Structure:** Dual-conveyor setup (Conveyor 1 for feed/drop, Conveyor 2 for 3-box alignment)

---

## Pin Configuration

| Component | Pin Name | ESP32 GPIO |
| :--- | :--- | :--- |
| **Conveyor 1 (Pair 1)** | `ENA` (PWM Speed) | `13` |
| | `IN1` / `IN2` | `27` / `26` |
| **Conveyor 2 (Pair 2)** | `ENB` (PWM Speed) | `32` |
| | `IN3` / `IN4` | `25` / `33` |
| **HC-SR04 Ultrasonic** | `TRIG` | `5` |
| | `ECHO` (via divider) | `35` |
| **TCS3200 Color Sensor** | `S0` / `S1` | `19` / `18` |
| | `S2` / `S3` | `17` / `16` |
| | `OUT` | `4` |

---

## Sorting Workflow
1. Cube starts beneath the **TCS3200** color sensor and its color is captured.
2. Conveyor 1 advances the cube to the **HC-SR04** ultrasonic sensor and stops.
3. The ESP32 calculates height (`BASELINE_EMPTY_CM - distance`) and classifies the cube.
4. Conveyor 2 aligns the corresponding box (**Box 1**, **Box 2**, or **Box 3**).
5. Conveyor 1 restarts and advances **25 cm** to drop the cube into its box.

---

## Calibration Constants
Current baseline and threshold values in `esp32_sorter_mqtt.ino`:
- `BASELINE_EMPTY_CM`: `9.5 cm`
- `MIN_OBJECT_HEIGHT_CM`: `0.8 cm`
- `BIG_CUBE_MIN_CM`: `3.05 cm`
- `DIST_ULTRASONIC_TO_DROP_CM`: `25.0 cm`

*(Adjust `CONV1_SPEED_PWM`, `CONV2_SPEED_PWM`, `CONV1_SPEED_CM_PER_SEC`, and `CONV2_STEP_MS` to match your belt speeds and mechanical spacing.)*

---

## MQTT Topics
- **Status (Publish):** `sorter/status` — JSON telemetry containing `state`, `auto`, `cube`, `height_cm`, `target_box`, `current_box`, and `note`.
- **Commands (Subscribe):** `sorter/cmd` — Accepts `AUTO_ON`, `AUTO_OFF`, `CYCLE`, `STOP`, `CONV1_FWD`, `CONV1_REV`, `CONV2_FWD`, and `CONV2_REV`.

---

## Getting Started

### 1. ESP32 Firmware
1. Open `esp32_sorter_mqtt.ino` in the **Arduino IDE**.
2. Install the **PubSubClient** library by Nick O'Leary via the Library Manager.
3. Update `WIFI_SSID`, `WIFI_PASSWORD`, and `MQTT_BROKER` with your own credentials before flashing.
4. Select your ESP32 board and COM port, then click **Upload**.

### 2. Python Tkinter Dashboard
1. Install the MQTT client dependency:
   ```bash
   pip install paho-mqtt
