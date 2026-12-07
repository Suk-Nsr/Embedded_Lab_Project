# 📡 คู่มือส่งต่องานส่วน IoT Bridge (`ESP32-S3`) — ParcelGuard

เอกสารนี้สรุปสิ่งที่ฝั่ง **`IoT_Bridge/` (ESP32-S3 N16R8)** ต้องทำเพื่อให้เชื่อมต่อกับ **STM32 (`Embedded_Firmware/`)** และ **Web Dashboard (`Frontend/`)** ได้สมบูรณ์ครับ

> **สถานะปัจจุบันของทีม:**
> * **`Embedded_Firmware/` (STM32):** เสร็จสมบูรณ์แล้ว (พร้อมส่ง/รับ UART ตามโปรโตคอลด้านล่าง)
> * **`Frontend/` (Web App):** เสร็จสมบูรณ์แล้ว (เชื่อมต่อ Firebase ใน `Frontend/js/config.js` พร้อมใช้งานและ Deploy)
> * **`IoT_Bridge/` (ESP32-S3):** เสร็จสมบูรณ์แล้วใน [`ParcelGuard_Bridge.ino`](./ParcelGuard_Bridge/ParcelGuard_Bridge.ino) (เอกสารนี้เก็บไว้อ้างอิงขั้นตอนการเชื่อมต่อและ Gotchas หน้างาน)

---

## 1. การต่อสายฮาร์ดแวร์กับ STM32 (UART)

> [!CAUTION]
> **กฎเหล็กด้านความปลอดภัยทางไฟฟ้า:**
> * **ห้ามต่อขาไฟ `3.3V` หรือ `5V` ของบอร์ด STM32 ชนกับขาไฟของ ESP32-S3 เด็ดขาด** (เพราะทั้งสองบอร์ดรับไฟจาก USB ของตัวเองอยู่แล้ว)
> * **ต้องต่อสาย `GND` ร่วมกันเสมอ** เพื่อให้ระดับแรงดันอ้างอิง 0V ตรงกัน

| STM32 NUCLEO-F411RE | NodeMCU ESP32-S3 | ทิศทางข้อมูล | หมายเหตุ |
| :--- | :--- | :--- | :--- |
| **`D8`** (`PA9` / `USART1_TX`) | **`GPIO 18`** (`RX1`) | STM32 $\rightarrow$ ESP32-S3 | รับสถานะ/เหตุการณ์จาก STM32 |
| **`D2`** (`PA10` / `USART1_RX`) | **`GPIO 17`** (`TX1`) | ESP32-S3 $\rightarrow$ STM32 | ส่งคำสั่งควบคุม (`M`, `T`, `R`) |
| **`GND`** | **`GND`** | ร่วมกัน | กราวด์อ้างอิงร่วม |

* **ตั้งค่า Serial1 บน ESP32-S3:** `115200` bps (`8-N-1`)
  ```cpp
  Serial1.begin(115200, SERIAL_8N1, 18, 17); // RX = GPIO 18, TX = GPIO 17
  ```

---

## 2. สิ่งที่ต้องทำทีละขั้น (Checklist)

### ขั้นที่ 1: เตรียมโปรเจกต์ Firebase Realtime Database
1. เข้า Firebase Console $\rightarrow$ สร้างโปรเจกต์ $\rightarrow$ เปิดใช้งาน **Realtime Database** (เลือก Region `asia-southeast1`, เริ่มด้วย Test mode ตามกฎใน [Frontend/SCHEMA.md](../Frontend/SCHEMA.md#L67-L77))
2. นำค่า **Web App Config** (`apiKey`, `authDomain`, `databaseURL`, `projectId`, `appId`) ส่งให้ **Yok** นำไปใส่ใน [Frontend/js/config.js](../Frontend/js/config.js) เพื่อให้เว็บเชื่อมฐานข้อมูลเดียวกันได้

### ขั้นที่ 2: เตรียม Environment และ Wi-Fi บน ESP32-S3
1. ติดตั้งบอร์ด **ESP32** ใน Arduino IDE (หรือ PlatformIO) และติดตั้งไลบรารี Firebase (เช่น `Firebase_ESP_Client` หรือ `FirebaseClient` ของ Mobizt)
2. เขียนโค้ดเชื่อมต่อ Wi-Fi พร้อมระบบ **Auto-Reconnect** (หลีกเลี่ยงการใช้ `delay()` ยาวๆ ใน `loop()` ให้ใช้ `millis()` แทน เพื่อไม่ให้พลาดข้อมูลจาก UART)

### ขั้นที่ 3: Uplink — อ่าน UART จาก STM32 แล้วเขียนขึ้น Firebase
อ่านข้อมูลจาก `Serial1` ทีละบรรทัด (จบด้วย `\n` / `\r\n`) รูปแบบที่ STM32 ส่งมาจะมีทั้งหมด 5 แบบ:

| ข้อความที่ STM32 ส่งมา | อัปเดต `/parcelguard/status` | Push เข้า `/parcelguard/events` |
| :--- | :--- | :--- |
| `ParcelGuard STM32 Ready!` | `updatedAt` อย่างเดียว | `type: "BOOT"` |
| `EVENT: PARCEL_IN \| P:1,V:0,A:<0\|1>` | `parcel`, `vibration`, `alarm`, `updatedAt` | `type: "PARCEL_IN"` |
| `EVENT: PARCEL_OUT \| P:0,V:0,A:<0\|1>` | `parcel`, `vibration`, `alarm`, `updatedAt` | `type: "PARCEL_OUT"` |
| `ALERT: TAMPER_DETECTED \| P:<0\|1>,V:1,A:1` | `parcel`, `vibration`, `alarm`, `updatedAt` | `type: "TAMPER_DETECTED"` |
| `P:<0\|1>,V:0,A:<0\|1>` *(Heartbeat ทุก 3 วินาที)* | `parcel`, `vibration`, `alarm`, `updatedAt` | *(ไม่ต้อง Push)* |

* **จุดสำคัญ:**
  * ใช้ Server Timestamp ของ Firebase (`{".sv": "timestamp"}`) สำหรับ `updatedAt` และ `ts` (**ห้าม** ใช้ `millis()` ของ ESP32 เพราะเว็บเทียบกับเวลาจริง `Date.now()`)
  * **ชนิดข้อมูลต้องเป็นตัวเลข (Integer):** ใน `status` และ `events` ฟิลด์ `parcel`, `vibration`, `alarm` **ต้องเขียนเป็นตัวเลข `0` หรือ `1`** (ห้ามส่งเป็น String `"0"` / `"1"` เพราะใน JS ค่า `"0"` จะถือเป็น `true` ทำให้เว็บแสดงว่ามีพัสดุและไซเรนดังตลอดเวลา!)
  * **ต้องใช้ `.push()` (Auto Push ID) สำหรับ `/parcelguard/events`:** หน้าเว็บดึงข้อมูลด้วย `limitToLast(20)` โดยเรียงตามเวลาจาก Push ID
  * **ต้องอัปเดต `status/updatedAt` ทุกครั้งที่ได้รับ Heartbeat** เพราะหน้าเว็บจะขึ้นสถานะกล่องเป็น **Offline** หาก `updatedAt` ไม่อัปเดตเกิน 10 วินาที
  * **ทริคการ Parse:**
    * ข้อความจาก STM32 จบด้วย `\r\n` $\rightarrow$ ให้ `.trim()` ตัด `\r` ทิ้งก่อนเทียบสตริงเสมอ
    * บรรทัด `ParcelGuard STM32 Ready!` **ไม่มี** `P:x,V:x,A:x` ต่อท้าย (และเมื่อ STM32 รีบูต สถานะเริ่มต้นคือ `parcel=0, vibration=0, alarm=0`)
    * อีก 4 บรรทัดที่เหลือจะลงท้ายด้วย `P:<d>,V:<d>,A:<d>` เสมอ สามารถหาคำว่า `"P:"` แล้วใช้ `sscanf(ptr, "P:%d,V:%d,A:%d", &p, &v, &a)` ดึงค่าได้ทันที
    * **ห้ามรอข้อความ Boot ก่อนเริ่มทำงาน:** หาก ESP32-S3 เปิดเครื่องทีหลัง STM32 ให้เริ่มอัปเดตสถานะจาก Heartbeat (`P:x,V:0,A:x` ที่มาทุก 3 วิ) ได้ทันที

### ขั้นที่ 4: Downlink — รับคำสั่งจาก Firebase แล้วส่งเข้า STM32
1. คอย Listen (แนะนำ **Firebase Stream** หรือ Poll ทุก ~300–500 ms เพราะเว็บมี ACK Timeout 8 วินาที) ที่ path `/parcelguard/command`:
   ```json
   {
     "cmd": "M" | "T" | "R",
     "id": "<random string>",
     "ts": 1234567890
   }
   ```
2. **ป้องกันคำสั่งเก่าทำงานซ้ำตอนบูต:** เมื่อ ESP32-S3 เพิ่งเปิดเครื่อง ให้จำค่า `id` ล่าสุดที่ค้างอยู่ใน `/parcelguard/command` ไว้ก่อน (ไม่ต้องส่งลง STM32)
3. เมื่อพบ `id` ใหม่ที่ไม่ซ้ำกับค่าเดิม:
   * ส่งตัวอักษร **1 ไบต์เท่านั้น** ออกทาง `Serial1.write(cmd[0])` (**ห้ามใช้ `Serial1.println()`** เพราะ `\r\n` จะส่งเกินเข้าไปใน UART RX interrupt ของ STM32):
     * `'M'` = ปิดเสียงไซเรน (Mute)
     * `'T'` = สั่งเปิดไซเรนทดสอบ (Trigger Panic)
     * `'R'` = รีเซ็ตสถานะว่านำพัสดุออกแล้ว (STM32 จะส่ง `EVENT: PARCEL_OUT ...` กลับมาด้วย)
   * เขียนค่า `id` นั้นไปที่ **`/parcelguard/commandAck` ทันที** เพื่อแจ้งหน้าเว็บว่าคำสั่งถึงกล่องเรียบร้อยแล้ว

---

## 3. ข้อควรระวังหน้างาน (Gotchas จากโค้ดจริงของ STM32 & Frontend)
1. **คำสั่ง `'M'` และ `'T'` STM32 ไม่ได้ส่งบรรทัดตอบกลับทันที:**
   * ต่างจาก `'R'` ที่ STM32 ตอบ `EVENT: PARCEL_OUT` กลับมาทันที สำหรับ `'M'` และ `'T'` ฝั่ง STM32 จะเปลี่ยนค่า `alarm_active` เงียบๆ แล้วรอส่งสถานะ `A:0` / `A:1` ใน **Heartbeat รอบถัดไป (0–3 วินาที)**
   * **แนะนำ:** หลังส่ง `'M'` หรือ `'T'` เข้า `Serial1` แล้ว สามารถอัปเดต `/parcelguard/status/alarm` เป็น `0` หรือ `1` ไปพร้อมกับ `commandAck` ได้เลย หน้าเว็บจะได้สลับสี/ซ่อนแบนเนอร์เตือนภัยทันทีโดยไม่ต้องรอ Heartbeat 3 วิ (และห้าม push event `"PANIC"` จาก ESP32 เอง เพราะหน้าเว็บสร้างจาก `/command` ให้อัตโนมัติแล้ว)
2. **การเขย่ากล่องอาจส่ง `ALERT: TAMPER_DETECTED` มารัวทุก 200 ms:**
   * ฝั่ง STM32 ตั้ง Debounce ของเซ็นเซอร์สั่นไว้ที่ `200 ms` หากเขย่าต่อเนื่อง STM32 จะส่ง `ALERT: TAMPER_DETECTED` ออกมาติดๆ กัน
   * **แนะนำ:** ให้อัปเดต `/status` ทันทีหรือตามจังหวะที่เหมาะสม และ **Throttle การ push เข้า `/events`** สำหรับ `TAMPER_DETECTED` (เช่น Push ได้ไม่เกิน 1 ครั้งทุก 2–3 วินาที) เพื่อไม่ให้คำขอ HTTPS ไป Firebase คิวตันจนพลาด Heartbeat หรือ Command
3. **พอร์ต USB ของ ESP32-S3:** บอร์ด ESP32-S3 N16R8 มีช่อง USB 2 ช่อง (`USB` Native กับ `UART`) หาก Debug ผ่าน `Serial` ไม่ขึ้น ให้เช็กการตั้งค่า `USB CDC On Boot` ใน Arduino IDE ให้ตรงกับช่องที่เสียบ

---

## 4. เอกสารอ้างอิงเพิ่มเติมใน Repo
* โครงสร้าง JSON ของ Firebase แบบละเอียด: [Frontend/SCHEMA.md](../Frontend/SCHEMA.md)
* รายละเอียดขาต่อและโปรโตคอลฝั่ง STM32: [Embedded_Firmware/HARDWARE_SETUP.md](../Embedded_Firmware/HARDWARE_SETUP.md)
* โค้ดรับ-ส่ง UART ฝั่ง STM32: [Embedded_Firmware/Project_Firmware/Core/Src/main.c](../Embedded_Firmware/Project_Firmware/Core/Src/main.c)
* โค้ดอ่าน Firebase ฝั่ง Web App: [Frontend/js/dataSource.js](../Frontend/js/dataSource.js) และ [Frontend/js/app.js](../Frontend/js/app.js)
* ขั้นตอนการใช้งานจริง: คัดลอก [`secrets.example.h`](./ParcelGuard_Bridge/secrets.example.h) เป็น `secrets.h` แล้วกรอกค่า Wi-Fi และ Firebase URL จากนั้น Flash [`ParcelGuard_Bridge.ino`](./ParcelGuard_Bridge/ParcelGuard_Bridge.ino) ลง ESP32-S3 (ทดสอบร่วมกับ `Embedded_Firmware/` และ `Frontend/` ในขั้น Integration Test `T26–T29` แล้ว)
