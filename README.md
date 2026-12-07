# ParcelGuard — Smart Parcel Box & Anti-Theft Siren

**Course:** `2110366 Embedded System Laboratory` (Fall 2026)  
**Team:**
- **Search** — Embedded Firmware & Project Manager (`Embedded_Firmware/`)
- **Than** — IoT Bridge & System Architecture (`IoT_Bridge/`)
- **Yok** — Frontend Web & UI/UX (`Frontend/`)

ParcelGuard is an IoT-enabled smart parcel box that detects parcel deliveries, sounds an immediate anti-theft siren upon vibration/tampering, streams real-time state and event history to Firebase Realtime Database, and lets the owner monitor and control the box remotely from a mobile web dashboard (PWA).

---

## Key Features

- **Parcel Drop Detection:** Uses an IR obstacle sensor (`KY-032` / `IR-08H`, Lab No. 29) on STM32 `PB4` (`D5`, active-low) with a `>= 50 ms` digital glitch filter and `1000 ms` trigger cooldown, lighting onboard LED `LD2` (`PA5`) and sounding a `150 ms` confirmation beep.
- **Anti-Theft Vibration & Siren:** Uses a vibration switch (`KY-002`, Lab No. 2) wired to `PB0` (`A3`) on hardware interrupt `EXTI0` (`200 ms` debounce) to drive an active buzzer (`KY-012`, Lab No. 11) on `PA8` (`D7`) with a non-blocking `250 ms` siren toggle.
- **Physical & Remote Parcel Reset:** Clear parcel state locally via onboard button `B1` (`PC13`, `500 ms` debounce) or remotely via the web dashboard (`'R'` command).
- **Resilient STM32 ↔ ESP32-S3 UART Bridge:** `115200 bps` (`8-N-1`) serial link with interrupt-driven single-byte RX (`PA10` pull-up + `ORE`/`FE`/`NE` error recovery) and a `3000 ms` periodic heartbeat.
- **Cloud Telemetry & Mobile Web App (PWA):** Real-time updates on Firebase Realtime Database (`/parcelguard`), online/offline detection (`< 10 s`), event log (latest 20 events), remote **Mute Siren** (`M`), **Panic Siren** (`T`), and **Parcel Collected** (`R`) controls with command acknowledgment (`commandAck`), plus an offline `?mock=1` demo simulator.

---

## System Architecture

```mermaid
flowchart LR
    subgraph Sensors["Sensors & Actuator (3.3V)"]
        IR["KY-032 / IR-08H (No. 29)<br>Parcel Sensor"]
        VIB["KY-002 (No. 2)<br>Vibration Switch"]
        BUZ["KY-012 (No. 11)<br>Active Buzzer"]
    end

    subgraph STM32["STM32 NUCLEO-F411RE (Embedded_Firmware)"]
        CORE["84 MHz Cortex-M4<br>Glitch Filter, EXTI0, Buzzer, Heartbeat"]
        IO["Onboard LD2 (PA5) & B1 (PC13)<br>USART2 PC Debug (PA2/PA3)"]
    end

    subgraph ESP32["NodeMCU ESP32-S3 N16R8 (IoT_Bridge)"]
        BRIDGE["Wi-Fi STA + HTTPS REST<br>UART Parser & 450 ms Cmd Poller"]
    end

    subgraph Cloud["Cloud & Client (Frontend)"]
        FB["Firebase Realtime Database<br>/parcelguard (asia-southeast1)"]
        WEB["Web Dashboard PWA<br>HTML / CSS / ES Modules"]
    end

    IR -->|PB4 / D5| CORE
    VIB -->|PB0 / A3 EXTI0| CORE
    CORE -->|PA8 / D7| BUZ
    CORE <-->|USART1 115200 8-N-1<br>PA9 TX -> GPIO 18 RX1<br>PA10 RX <- GPIO 17 TX1| BRIDGE
    BRIDGE <-->|HTTPS PATCH / POST / GET / PUT| FB
    FB <-->|Realtime onValue / Command| WEB
```

---

## Repository Structure

```text
Embedded_Lab_Project/
├── Embedded_Firmware/               # STM32CubeIDE project for STM32 NUCLEO-F411RE
│   ├── HARDWARE_SETUP.md            # Wiring guide, pinout map, tuning & troubleshooting
│   └── Project_Firmware/
│       ├── Project_Firmware.ioc     # STM32CubeMX peripheral configuration
│       └── Core/
│           ├── Inc/main.h           # GPIO pin definitions & user labels
│           └── Src/main.c           # Non-blocking superloop, EXTI0 & USART1 IRQ logic
├── IoT_Bridge/                      # NodeMCU ESP32-S3 N16R8 Arduino sketch & specs
│   ├── HANDOFF.md                   # Integration checklist & hardware/cloud gotchas
│   ├── UART_PROTOCOL.md             # STM32 <-> ESP32-S3 serial framing specification
│   └── ParcelGuard_Bridge/
│       ├── ParcelGuard_Bridge.ino   # Wi-Fi, UART parser, Firebase telemetry & command bridge
│       └── secrets.example.h        # Template for Wi-Fi & Firebase credentials
├── Frontend/                        # Mobile-first Web Dashboard (PWA)
│   ├── README.md                    # Frontend features, local server & Vercel deployment
│   ├── SCHEMA.md                    # Firebase Realtime Database JSON contract
│   ├── index.html
│   ├── style.css
│   ├── manifest.webmanifest
│   ├── sw.js
│   ├── icons/
│   └── js/
│       ├── app.js                   # Dashboard UI state & rendering
│       ├── config.js                # Firebase Web SDK config & timing constants
│       └── dataSource.js            # Firebase RTDB & ?mock=1 demo simulator source
├── .gitignore
└── README.md
```

---

## Hardware Pinout Summary

| Component | Module / Lab No. | STM32 Pin (Header) | ESP32-S3 Pin | Notes |
| :--- | :--- | :--- | :--- | :--- |
| **IR Obstacle Sensor** | KY-032 / IR-08H (No. 29) | `PB4` (`D5`), `PB5` / `GND` (`EN`) | — | Active-Low input (`GPIO_PULLUP`); `EN` tied to `GND` to prevent 50 Hz noise |
| **Vibration Switch** | KY-002 (No. 2) | `PB0` (`A3`) | — | `EXTI0_IRQn` falling edge (`GPIO_PULLUP`), `200 ms` debounce |
| **Active Buzzer** | KY-012 (No. 11) | `PA8` (`D7`) | — | `3.3 V` Output Push-Pull (`HIGH` = ON, `LOW` = OFF) |
| **Onboard LED / Button** | LD2 / B1 | `PA5` / `PC13` | — | `LD2` indicates parcel present; `B1` clears parcel state |
| **UART1 (Bridge Bus)** | USART1 ↔ Serial1 | `PA9` (`D8` TX), `PA10` (`D2` RX) | `GPIO 18` (`RX1`), `GPIO 17` (`TX1`) | `115200 bps, 8-N-1`, `PA10` internal pull-up enabled |
| **UART2 (PC Debug)** | USART2 (ST-Link VCP) | `PA2` (TX), `PA3` (RX) | — | Mirrors STM32 uplink logs to PC at `115200 bps` |

> **Electrical Safety:** Share a common `GND` across all sensors, the STM32 Nucleo, and the ESP32-S3. **Never** connect the `3.3 V` or `5 V` power pins of the STM32 and ESP32-S3 together while both boards are powered over USB.

Detailed wiring instructions and hardware calibration notes are in [`Embedded_Firmware/HARDWARE_SETUP.md`](./Embedded_Firmware/HARDWARE_SETUP.md).

---

## Communication Protocol & Cloud Schema

### UART (`115200 bps, 8-N-1`)

| Direction | Frame / Byte | Meaning & Action |
| :--- | :--- | :--- |
| STM32 → ESP32 | `ParcelGuard STM32 Ready!` | Emitted once on STM32 boot (`BOOT` event) |
| STM32 → ESP32 | `EVENT: PARCEL_IN \| P:1,V:0,A:<0\|1>` | Parcel dropped (`>= 50 ms` IR detection) |
| STM32 → ESP32 | `EVENT: PARCEL_OUT \| P:0,V:0,A:<0\|1>` | Parcel collected via `B1` button or `'R'` command |
| STM32 → ESP32 | `ALERT: TAMPER_DETECTED \| P:<0\|1>,V:1,A:1` | Vibration `EXTI0` triggered (`200 ms` debounce) |
| STM32 → ESP32 | `P:<0\|1>,V:0,A:<0\|1>` | Periodic heartbeat every `3000 ms` |
| ESP32 → STM32 | `'M'` / `'T'` / `'R'` (1 raw byte) | Mute siren / Trigger panic siren / Reset parcel state |

### Firebase Realtime Database (`/parcelguard`)

- `/parcelguard/status` — `{ parcel, vibration, alarm, updatedAt }` (numeric `0`/`1`, server timestamp)
- `/parcelguard/events/<pushId>` — `{ type, parcel, alarm, ts }` (`BOOT`, `PARCEL_IN`, `PARCEL_OUT`, `TAMPER_DETECTED`)
- `/parcelguard/command` — `{ cmd, id, ts }` written by Web Dashboard, polled every `450 ms` by ESP32-S3
- `/parcelguard/commandAck` — `"<id>"` written by ESP32-S3 upon forwarding to STM32

See [`IoT_Bridge/UART_PROTOCOL.md`](./IoT_Bridge/UART_PROTOCOL.md) and [`Frontend/SCHEMA.md`](./Frontend/SCHEMA.md) for the complete specifications.

---

## Setup & Usage

1. **STM32 Firmware (`Embedded_Firmware/`):**
   - Open [`Embedded_Firmware/Project_Firmware`](./Embedded_Firmware/Project_Firmware) in **STM32CubeIDE**, build, and flash to the **STM32 NUCLEO-F411RE**.
   - Wire sensors and UART according to [`Embedded_Firmware/HARDWARE_SETUP.md`](./Embedded_Firmware/HARDWARE_SETUP.md).
2. **ESP32-S3 IoT Bridge (`IoT_Bridge/`):**
   - Copy [`IoT_Bridge/ParcelGuard_Bridge/secrets.example.h`](./IoT_Bridge/ParcelGuard_Bridge/secrets.example.h) to `secrets.h` (git-ignored) and fill in `WIFI_SSID`, `WIFI_PASSWORD`, and `FIREBASE_DATABASE_URL`.
   - Open [`IoT_Bridge/ParcelGuard_Bridge/ParcelGuard_Bridge.ino`](./IoT_Bridge/ParcelGuard_Bridge/ParcelGuard_Bridge.ino) in **Arduino IDE** (board: ESP32-S3) and flash at `115200` baud.
3. **Web Dashboard (`Frontend/`):**
   - Firebase config is stored in [`Frontend/js/config.js`](./Frontend/js/config.js) (`DB_ROOT = "parcelguard"`).
   - Run locally with any static server:
     ```bash
     cd Frontend
     python -m http.server 8000
     ```
     Open `http://localhost:8000` (append `?mock=1` to test UI flows without hardware or Firebase).
   - Deployed via **Vercel** with Root Directory set to `Frontend` (see [`Frontend/README.md`](./Frontend/README.md)).
