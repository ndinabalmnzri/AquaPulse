# 🐠 AquaPulse: Smart Aquarium Monitoring and Care Alert

An IoT smart aquarium that monitors its own water, controls equipment automatically, and sends live data to two cloud dashboards. It plays a different song for each care task and sounds an alarm tune when the water becomes unsafe.

Built as a mini project for **CBS 2383 Internet of Things** (Sem 5), with IoT security applied at the device, communication and application layers.

▶️ **Run the simulation:** [Wokwi project](https://wokwi.com/projects/481411630433275905)

---

## Screenshots

### Blynk dashboard
<img width="1450" height="822" alt="blynk-dashboard" src="https://github.com/user-attachments/assets/a3ed7bf1-82a0-4a3b-9c32-dc108cf34335" />

### AquaPulse web dashboard
<img width="1920" height="1080" alt="web-dashboard-1" src="https://github.com/user-attachments/assets/f0d0a98f-483b-46e7-80e4-f1bed9fb655b" />
<img width="1920" height="1080" alt="web-dashboard-2" src="https://github.com/user-attachments/assets/faaba484-1270-4e1c-a6df-010e25e29aea" />
<img width="1920" height="1080" alt="web-dashboard-3" src="https://github.com/user-attachments/assets/c99d685c-0d6b-4e4f-b8d1-7729a04decc4" />

### Wokwi simulation
<img width="1920" height="1080" alt="wokwi" src="https://github.com/user-attachments/assets/ee507438-6309-4423-b102-97740c385681" />

---

## Problem Statement

- Fish can become sick or die when the water is too hot or too cold.
- Poor water quality (wrong pH, cloudy water) also harms the fish.
- Feeding is often forgotten, or fish are overfed or underfed, especially when the owner is away.
- Many low-cost IoT devices ship with weak security, such as unencrypted data and default passwords (OWASP, 2018).

AquaPulse addresses both the **care problem** and the **security problem** in one system.

## Objectives

- Monitor water temperature, pH, turbidity and water level.
- Control the heater, fan and pump automatically using threshold rules.
- Schedule five care tasks: feeding, water change, filter maintenance, glass and decor washing, and health check.
- Send data to two cloud dashboards for remote monitoring.
- Apply IoT security at the device, communication and application layers.

## Features

- **Live monitoring** of temperature, pH, turbidity and water level (read every 2 seconds)
- **Local automatic control** on the ESP32, so the tank stays protected even if the internet drops
- **Care scheduler** with Auto mode (due tasks start themselves) and Manual mode (alerts only)
- **Music alerts**: a different jingle for each care task, plus an alarm tune for unsafe water
- **Two dashboards**: a Blynk dashboard and a custom web dashboard with role-based login
- **Start Care** from Blynk or the physical button
- **Security log** reviewed by the admin

## Automatic Control Logic

| Condition | Action |
|---|---|
| Temperature below 24 °C | Heater on |
| Temperature above 28 °C | Fan on |
| pH outside 6.5 to 8.0 | Alert |
| Turbidity above 60% | Pump on |
| Water level below 40% | Pump on |

## System Architecture

| Layer | Components |
|---|---|
| **Perception** | DS18B20 (temperature), pH and turbidity (analog inputs), HC-SR04 (water level), relay, LEDs, servo, buzzer, button, LCD, NeoPixel ring |
| **Edge** | ESP32 DevKit: threshold rules, local control, care scheduler, secure MQTT client |
| **Cloud / application** | EMQX Cloud broker (MQTT over TLS) with the web dashboard, and Blynk Cloud with the Blynk dashboard |

### Simulated hardware (Wokwi)

| Part | ESP32 pin |
|---|---|
| DS18B20 temperature sensor | GPIO 4 |
| pH sensor (potentiometer) | GPIO 35 |
| Turbidity sensor (potentiometer) | GPIO 32 |
| HC-SR04 trigger / echo | GPIO 27 / GPIO 26 |
| Push button (Start Care) | GPIO 15 |
| Servo (feeder) | GPIO 18 |
| Buzzer | GPIO 19 |
| Relay (pump) | GPIO 23 |
| NeoPixel ring | GPIO 16 |
| Heater LED (red) | GPIO 13 |
| Fan LED (blue) | GPIO 14 |
| LCD 16x2 | I2C |

## Security Implementation

| Layer | Measure |
|---|---|
| Device | Tamper-evident locked enclosure (design measure, not built in Wokwi) |
| Communication | MQTT over TLS (port 8883), WebSocket Secure (port 8084), plain MQTT on port 1883 refused |
| Cloud | One broker account per user, per-account topic ACLs, unique Blynk token per device |
| Application | Admin and viewer roles (viewers are read only), command validation rejects unknown commands, security log |

## Testing and Verification

**Functional tests**

| ID | Test |
|---|---|
| T1 | Startup: all connected |
| T2 | Normal: all values safe |
| T3 | Low temperature: heater on |
| T4 | High temperature: fan on |
| T5 | pH out of range: alert |
| T6 | Low water: pump on |
| T7 | Cloudy water: pump on |
| T8 | Feed now: servo moves |
| T9 | Care task: LCD and song |
| T10 | Offline: dashboard warns |

**Security tests**

| ID | Test |
|---|---|
| S1 | Browser connects over wss |
| S2 | Port 8883 open, 1883 refused |
| S3 | Wrong login refused |
| S4 | Viewer blocked and logged |
| S5 | Bad ESP32 password refused |
| S6 | Unknown command rejected |
| S7 | Wrong Blynk token refused |

## Repository Structure

```
AquaPulse/
├── README.md
├── .gitignore
├── firmware/
│   ├── sketch.ino
│   ├── diagram.json
│   ├── libraries.txt
│   ├── wokwi-project.txt
│   └── secrets.example.h
├── dashboard/
│   └── index.html
├── docs/
│   └── CBS2383_Mini_Project_Slide.pdf
└── screenshots/
```

## Getting Started

### 1. Firmware (Wokwi)

1. Open the [Wokwi project](https://wokwi.com/projects/481411630433275905), or import the files in `firmware/` into a new ESP32 project.
2. Replace the `YOUR_...` placeholders in `sketch.ino` with your own values:
   - `BLYNK_TEMPLATE_ID`, `BLYNK_AUTH_TOKEN` (in `sketch.ino` and `secrets.example.h`)
   - `MQTT_PASS` (your EMQX device password)
3. Set your EMQX broker host in `sketch.ino` (`MQTT_HOST`).
4. Press **Start Simulation**. The simulation uses the `Wokwi-GUEST` Wi-Fi network.

Required libraries are listed in `libraries.txt`: Blynk, PubSubClient, ESP32Servo, LiquidCrystal I2C, OneWire, DallasTemperature, Adafruit NeoPixel.

### 2. Blynk dashboard

The Blynk template could not be exported, so recreate it manually:

1. Create a template named **AquaPulse** (hardware: ESP32, connection: WiFi).
2. Add datastreams and widgets. These virtual pins are used in `sketch.ino`:

| Pin | Direction | Purpose |
|---|---|---|
| V1 | Dashboard to device | Start Care button |
| V14 | Dashboard to device | Auto mode switch |
| V2 | Device to dashboard | Water temperature |
| V3 | Device to dashboard | Water level |
| V4 | Device to dashboard | Now playing (song) |
| V5 | Device to dashboard | pH |
| V6 | Device to dashboard | Turbidity |
| V11 | Device to dashboard | Alert level |
| V13 | Device to dashboard | Next care task |
| V15 | Device to dashboard | Care schedule |
| V16 | Device to dashboard | Alert message |

3. Create a device from the template and copy its auth token into `secrets.h`.

See the screenshot above for the dashboard layout.

### 3. Web dashboard

1. Open `dashboard/index.html` in a browser, or host it with GitHub Pages.
2. Sign in with the username and password of your EMQX broker account (admin or viewer).

## Limitations and Future Work

| Limitation | Planned fix |
|---|---|
| Simulated sensors (pH and turbidity are potentiometers) | Use real water sensors |
| Broker certificate not verified in simulation | Store the CA certificate on the ESP32 |
| Blynk link not encrypted in simulation (TCP 80) | Enable Blynk TLS on port 443 |
| Open Wi-Fi (Wokwi-GUEST) | Use an encrypted WPA2 network |
| iptables firewall is design only | Apply the iptables rules on a gateway |

Machine learning, multiple tanks and real hardware are outside the scope of this project.

## Team

| Name | Role |
|---|---|
| Nur Farisha binti Mohamad Saad | Cloud Security and Web Dashboard Lead |
| Nurdina Balqis binti Mohd Nazari | Hardware and Firmware Lead |
| Tessa Aryanna Cham | Testing and Documentation Lead |

**Course:** CBS 2383 Internet of Things | Sem 5 CBS 10
**Lecturer:** Muhammad Luqman Hakim Mohd Sabani

## Reference

- OWASP (2018). *Internet of Things Top 10.*
