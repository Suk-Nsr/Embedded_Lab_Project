# ParcelGuard — Cloud Data Contract (Firebase Realtime Database)

This file is the agreement between the **ESP32-S3 bridge** (`IoT_Bridge/`) and the **Web Dashboard** (`Frontend/`).
If either side changes a path or field name, update this file.

- Platform: **Firebase Realtime Database**
- Root path: `/parcelguard`
- All timestamps: **milliseconds since epoch** (use Firebase server timestamp `{".sv":"timestamp"}`)

## Tree

```
/parcelguard
├── status                 ← ESP32 writes, Web reads
│   ├── parcel     : 0 | 1        (P)
│   ├── vibration  : 0 | 1        (V)
│   ├── alarm      : 0 | 1        (A)
│   └── updatedAt  : <server ts>  (updated on EVERY line from STM32, incl. heartbeat)
│
├── events/<pushId>        ← ESP32 pushes, Web reads (last 20)
│   ├── type   : "PARCEL_IN" | "PARCEL_OUT" | "TAMPER_DETECTED" | "BOOT"
│   ├── parcel : 0 | 1
│   ├── alarm  : 0 | 1
│   └── ts     : <server ts>
│
├── command                ← Web writes, ESP32 reads
│   ├── cmd : "M" | "T" | "R"
│   ├── id  : "<random string>"
│   └── ts  : <server ts>
│
└── commandAck : "<id>"    ← ESP32 writes after forwarding the command to STM32
```

## ESP32: STM32 UART → Firebase

STM32 sends lines on USART1 at 115200 8-N-1 (see `Embedded_Firmware/HARDWARE_SETUP.md` §5).

| UART line from STM32 | Write `status` | Push to `events` |
| :--- | :--- | :--- |
| `ParcelGuard STM32 Ready!` | `updatedAt` only | `type: "BOOT"` |
| `EVENT: PARCEL_IN \| P:1,V:0,A:x` | parcel, vibration, alarm, updatedAt | `type: "PARCEL_IN"` |
| `EVENT: PARCEL_OUT \| P:0,V:0,A:x` | parcel, vibration, alarm, updatedAt | `type: "PARCEL_OUT"` |
| `ALERT: TAMPER_DETECTED \| P:x,V:1,A:1` | parcel, vibration, alarm, updatedAt | `type: "TAMPER_DETECTED"` |
| `P:x,V:0,A:x` (heartbeat, every 3 s) | parcel, vibration, alarm, updatedAt | — |

Parsing tip: every line ends with `P:<d>,V:<d>,A:<d>`, so find `"P:"` and `sscanf(p, "P:%d,V:%d,A:%d", ...)`.
The event type is whatever comes between `EVENT: ` / `ALERT: ` and ` |`.

> The dashboard shows the box as **offline** if `status/updatedAt` is older than 10 s,
> so the heartbeat must update `updatedAt` every time.

## ESP32: Firebase → STM32 UART

1. Listen (stream) on `/parcelguard/command`.
2. When `id` is new (≠ last handled id): `Serial1.write(cmd[0])` — a single byte `'M'`, `'T'` or `'R'`.
3. Write `/parcelguard/commandAck = id`. The dashboard shows "delivered to the box" when it sees this.

| cmd | Meaning (handled in STM32 `HAL_UART_RxCpltCallback`) |
| :-: | :--- |
| `M` | Mute siren (alarm → 0) |
| `T` | Trigger panic siren (alarm → 1) |
| `R` | Reset parcel → empty (STM32 replies `EVENT: PARCEL_OUT ...`) |

Ignore the command already sitting in `/command` when the ESP32 boots (store its `id` as handled),
otherwise an old command would replay after every reset.

## Database rules (lab demo only)

Test-mode rules — fine for the demo, **not** for real use:

```json
{
  "rules": {
    "parcelguard": { ".read": true, ".write": true }
  }
}
```
