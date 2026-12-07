# ParcelGuard — Task 18: STM32 ↔ ESP32-S3 UART Protocol Spec

This document specifies the serial protocol between the **STM32 NUCLEO-F411RE** (`Embedded_Firmware/`) and **NodeMCU ESP32-S3 N16R8** (`IoT_Bridge/`) and defines the ESP32-S3 parser behavior implemented in [`ParcelGuard_Bridge.ino`](./ParcelGuard_Bridge/ParcelGuard_Bridge.ino).

---

## 1. Physical Layer & Wiring

* **Baud / Framing:** `115200` bps, `8-N-1`, no hardware flow control (`USART1` on STM32, `Serial1` on ESP32-S3)
* **Logic Level:** `3.3 V` TTL on both boards

| STM32 NUCLEO-F411RE | ESP32-S3 N16R8 | Direction | Purpose |
| :--- | :--- | :--- | :--- |
| `D8` (`PA9` / `USART1_TX`) | `GPIO 18` (`RX1`) | STM32 → ESP32-S3 | Uplink status, events, alerts |
| `D2` (`PA10` / `USART1_RX`) | `GPIO 17` (`TX1`) | ESP32-S3 → STM32 | Downlink single-byte commands |
| `GND` | `GND` | Common | Shared 0 V reference |

> **Electrical safety:** Never connect `3.3V` or `5V` power pins between the two boards when both are USB-powered.

---

## 2. Uplink Frames (`STM32 → ESP32-S3`)

All uplink frames are ASCII lines terminated by `\r\n`.

| Frame Kind | Exact Line Format | Frequency / Trigger | Parsed Fields |
| :--- | :--- | :--- | :--- |
| `BOOT` | `ParcelGuard STM32 Ready!` | Once on STM32 power-on / reset | No `P/V/A` suffix (`parcel=0, vibration=0, alarm=0` on STM32 boot) |
| `EVENT` | `EVENT: PARCEL_IN \| P:1,V:0,A:<0\|1>` | Parcel drop passes 50 ms glitch filter | `eventName="PARCEL_IN"`, `parcel=1`, `vibration=0`, `alarm=0\|1` |
| `EVENT` | `EVENT: PARCEL_OUT \| P:0,V:0,A:<0\|1>` | Nucleo `B1` button press or `'R'` command when parcel present | `eventName="PARCEL_OUT"`, `parcel=0`, `vibration=0`, `alarm=0\|1` |
| `ALERT` | `ALERT: TAMPER_DETECTED \| P:<0\|1>,V:1,A:1` | Vibration EXTI0 falling edge (200 ms debounce) | `eventName="TAMPER_DETECTED"`, `parcel=0\|1`, `vibration=1`, `alarm=1` |
| `HEARTBEAT` | `P:<0\|1>,V:0,A:<0\|1>` | Periodic every `3000 ms` | `parcel=0\|1`, `vibration=0`, `alarm=0\|1` |

### Parser Rules (ESP32-S3)
1. **Non-blocking accumulation:** Read bytes from `Serial1` into a fixed buffer (`128` bytes) until `\n` (strip `\r`). If a line exceeds the buffer, discard until the next `\n`.
2. **Trimming:** Strip leading/trailing whitespace and `\r`.
3. **Validation:**
   * If line equals `ParcelGuard STM32 Ready!` → `MSG_BOOT`.
   * Otherwise locate `P:` and parse `sscanf(ptr, "P:%d,V:%d,A:%d%n", &p, &v, &a, &consumed)`:
     * Must match all 3 fields (`== 3`), reach end of string (`ptr[consumed] == '\0'`), and have values strictly in `{0, 1}`.
     * Lines prefixed with `EVENT: <NAME> | ` → `MSG_EVENT`.
     * Lines prefixed with `ALERT: <NAME> | ` → `MSG_ALERT`.
     * Lines starting directly with `P:` → `MSG_HEARTBEAT`.
     * Any partial or malformed line (e.g., booting mid-frame) → `MSG_UNKNOWN` (ignored without altering state).
4. **Startup sync:** Do not block waiting for `ParcelGuard STM32 Ready!`; begin updating state as soon as the first valid heartbeat or event arrives.

---

## 3. Downlink Commands (`ESP32-S3 → STM32`)

Commands are transmitted as **1 raw byte** via `Serial1.write(cmd)` (**never** append `\r` or `\n`).

| Byte | Action on STM32 (`HAL_UART_RxCpltCallback`) | STM32 Uplink Reply |
| :---: | :--- | :--- |
| `'M'` (or `'m'`) | Mute siren (`alarm_active = false`, `BUZZER_OFF()`) | Reflected on next 3 s heartbeat (`A:0`) |
| `'T'` (or `'t'`) | Trigger panic siren (`alarm_active = true`) | Reflected on next 3 s heartbeat (`A:1`) |
| `'R'` (or `'r'`) | Reset parcel (`remote_reset_requested = true`) | Emits `EVENT: PARCEL_OUT \| P:0,V:0,A:<0\|1>` if `parcel_present` was `1` |
