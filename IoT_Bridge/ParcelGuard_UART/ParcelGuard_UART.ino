/**
 * ParcelGuard — Task 18: STM32 UART Protocol Parser & Command Relay Test
 * Target Board : NodeMCU ESP32-S3 (ESP32-S3 N16R8)
 *
 * Wiring (Hardware Serial1, 115200 8-N-1):
 *   STM32 D8 (PA9 / TX) -> ESP32-S3 GPIO 18 (RX1)
 *   STM32 D2 (PA10 / RX) <- ESP32-S3 GPIO 17 (TX1)
 *   STM32 GND            -- ESP32-S3 GND
 *   (NEVER connect 3.3V or 5V pins between the two boards!)
 *
 * Serial Monitor interactive commands (115200 baud):
 *   - Type M, T, or R + Enter : sends single-byte command to STM32 over Serial1
 *   - Paste any STM32 frame   : tests the parser locally without STM32 attached
 *     e.g. EVENT: PARCEL_IN | P:1,V:0,A:0
 *          ALERT: TAMPER_DETECTED | P:1,V:1,A:1
 *          P:1,V:0,A:0
 *          ParcelGuard STM32 Ready!
 *   - Type ? + Enter          : prints banner and help
 */

#include <Arduino.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

// ============================================================================
// UART1 Pin & Buffer Configuration
// ============================================================================
static const int      STM32_UART_RX_PIN   = 18;
static const int      STM32_UART_TX_PIN   = 17;
static const uint32_t STM32_UART_BAUD     = 115200;
static const size_t   UART_LINE_BUF_SIZE  = 128;

// ============================================================================
// Parsed Message Types
// ============================================================================
enum UartMsgKind {
  MSG_UNKNOWN = 0,
  MSG_BOOT,
  MSG_EVENT,
  MSG_ALERT,
  MSG_HEARTBEAT
};

struct ParcelGuardMessage {
  UartMsgKind kind;
  char        eventName[32];
  bool        hasState;
  int         parcel;
  int         vibration;
  int         alarm;
};

struct ParcelGuardState {
  int           parcel;
  int           vibration;
  int           alarm;
  unsigned long lastRxMs;
  uint32_t      rxCount;
  uint32_t      parseErrors;
};

// ============================================================================
// Runtime Buffers & State
// ============================================================================
static char   uartRxBuf[UART_LINE_BUF_SIZE];
static size_t uartRxLen      = 0;
static bool   uartRxOverflow = false;

static char   usbRxBuf[UART_LINE_BUF_SIZE];
static size_t usbRxLen = 0;

static bool             serialWasOpen = false;
static ParcelGuardState boxState      = { 0, 0, 0, 0, 0, 0 };

// ============================================================================
// Helpers
// ============================================================================
static const char* msgKindToString(UartMsgKind kind) {
  switch (kind) {
    case MSG_BOOT:      return "BOOT";
    case MSG_EVENT:     return "EVENT";
    case MSG_ALERT:     return "ALERT";
    case MSG_HEARTBEAT: return "HEARTBEAT";
    default:            return "UNKNOWN";
  }
}

static void trimInPlace(char* s) {
  if (!s) return;

  size_t len = strlen(s);
  while (len > 0 && isspace((unsigned char)s[len - 1])) {
    s[--len] = '\0';
  }

  size_t start = 0;
  while (s[start] != '\0' && isspace((unsigned char)s[start])) {
    start++;
  }
  if (start > 0) {
    memmove(s, s + start, len - start + 1);
  }
}

/**
 * Parse a single trimmed line from STM32 into a structured ParcelGuardMessage.
 * Returns true if the line matches one of the 5 valid STM32 frame formats.
 */
bool parseStm32Line(const char* rawLine, ParcelGuardMessage* out) {
  if (!rawLine || !out) return false;

  memset(out, 0, sizeof(*out));
  out->kind = MSG_UNKNOWN;

  char line[UART_LINE_BUF_SIZE];
  strncpy(line, rawLine, sizeof(line) - 1);
  line[sizeof(line) - 1] = '\0';
  trimInPlace(line);

  if (line[0] == '\0') return false;

  // 1. Boot frame (no P:x,V:x,A:x suffix)
  if (strcmp(line, "ParcelGuard STM32 Ready!") == 0) {
    out->kind = MSG_BOOT;
    strncpy(out->eventName, "BOOT", sizeof(out->eventName) - 1);
    out->hasState = false;
    return true;
  }

  // 2. Determine frame category and extract event/alert name if applicable
  const char* statePtr = nullptr;

  if (strncmp(line, "EVENT: ", 7) == 0 || strncmp(line, "ALERT: ", 7) == 0) {
    out->kind = (line[0] == 'E') ? MSG_EVENT : MSG_ALERT;

    const char* nameStart = line + 7;
    const char* pipePtr   = strchr(nameStart, '|');
    if (!pipePtr) return false;

    size_t nameLen = (size_t)(pipePtr - nameStart);
    if (nameLen >= sizeof(out->eventName)) {
      nameLen = sizeof(out->eventName) - 1;
    }
    memcpy(out->eventName, nameStart, nameLen);
    out->eventName[nameLen] = '\0';
    trimInPlace(out->eventName);

    if (out->eventName[0] == '\0') return false;

    statePtr = strstr(pipePtr + 1, "P:");
  } else if (strncmp(line, "P:", 2) == 0) {
    out->kind = MSG_HEARTBEAT;
    statePtr  = line;
  } else {
    return false;
  }

  if (!statePtr) return false;

  // 3. Parse P:<0|1>,V:<0|1>,A:<0|1> strictly
  int p = -1, v = -1, a = -1;
  int consumed = 0;
  if (sscanf(statePtr, "P:%d,V:%d,A:%d%n", &p, &v, &a, &consumed) != 3) {
    return false;
  }
  if (statePtr[consumed] != '\0') return false;
  if ((p != 0 && p != 1) || (v != 0 && v != 1) || (a != 0 && a != 1)) {
    return false;
  }

  out->hasState  = true;
  out->parcel    = p;
  out->vibration = v;
  out->alarm     = a;
  return true;
}

/**
 * Apply a parsed STM32 frame to local state and log the result.
 */
void handleParsedMessage(const char* rawLine, const char* sourceTag) {
  ParcelGuardMessage msg;
  if (!parseStm32Line(rawLine, &msg)) {
    boxState.parseErrors++;
    Serial.printf("[%s] Ignored invalid/partial line: \"%s\" (errors=%lu)\n",
                  sourceTag, rawLine, (unsigned long)boxState.parseErrors);
    return;
  }

  boxState.lastRxMs = millis();
  boxState.rxCount++;

  if (msg.kind == MSG_BOOT) {
    boxState.parcel    = 0;
    boxState.vibration = 0;
    boxState.alarm     = 0;
    Serial.printf("[%s] Parsed -> kind=%s | event=%s (state reset to P:0 V:0 A:0)\n",
                  sourceTag, msgKindToString(msg.kind), msg.eventName);
    return;
  }

  if (msg.hasState) {
    boxState.parcel    = msg.parcel;
    boxState.vibration = msg.vibration;
    boxState.alarm     = msg.alarm;
  }

  if (msg.kind == MSG_HEARTBEAT) {
    Serial.printf("[%s] Parsed -> kind=HEARTBEAT | P=%d V=%d A=%d (#%lu)\n",
                  sourceTag, msg.parcel, msg.vibration, msg.alarm,
                  (unsigned long)boxState.rxCount);
  } else {
    Serial.printf("[%s] Parsed -> kind=%s | event=%s | P=%d V=%d A=%d (#%lu)\n",
                  sourceTag, msgKindToString(msg.kind), msg.eventName,
                  msg.parcel, msg.vibration, msg.alarm,
                  (unsigned long)boxState.rxCount);
  }
}

/**
 * Send a single-byte downlink command ('M', 'T', or 'R') to STM32 over Serial1.
 * Never appends CR/LF because STM32 HAL_UART_RxCpltCallback reads 1 byte at a time.
 */
bool sendStm32Command(char rawCmd) {
  char cmd = (char)toupper((unsigned char)rawCmd);
  if (cmd != 'M' && cmd != 'T' && cmd != 'R') {
    return false;
  }

  Serial1.write((uint8_t)cmd);
  Serial.printf("[TX -> STM32] Sent 1-byte command '%c'\n", cmd);
  return true;
}

void printUartBanner() {
  Serial.println();
  Serial.println(F("================================================"));
  Serial.println(F(" ParcelGuard ESP32-S3 — Task 18 UART Parser"));
  Serial.println(F("================================================"));
  Serial.printf("[UART1] RX=GPIO %d <- STM32 D8(PA9), TX=GPIO %d -> STM32 D2(PA10) @ %lu bps\n",
                STM32_UART_RX_PIN, STM32_UART_TX_PIN, (unsigned long)STM32_UART_BAUD);
  Serial.printf("[State] P=%d V=%d A=%d | rxCount=%lu | parseErrors=%lu\n",
                boxState.parcel, boxState.vibration, boxState.alarm,
                (unsigned long)boxState.rxCount, (unsigned long)boxState.parseErrors);
  Serial.println(F("[Help] Send M / T / R to STM32, or paste a test line (e.g. P:1,V:0,A:0)."));
}

/**
 * Non-blocking read of incoming STM32 lines on Serial1.
 */
void pollStm32Uart() {
  while (Serial1.available() > 0) {
    char c = (char)Serial1.read();
    if (c == '\r') continue;

    if (c == '\n') {
      if (uartRxOverflow) {
        uartRxOverflow = false;
        uartRxLen      = 0;
        boxState.parseErrors++;
        Serial.println(F("[UART1] Discarded oversized line"));
        continue;
      }
      if (uartRxLen > 0) {
        uartRxBuf[uartRxLen] = '\0';
        handleParsedMessage(uartRxBuf, "UART1");
        uartRxLen = 0;
      }
    } else if (!uartRxOverflow) {
      if (uartRxLen < sizeof(uartRxBuf) - 1) {
        uartRxBuf[uartRxLen++] = c;
      } else {
        uartRxOverflow = true;
      }
    }
  }
}

/**
 * Read interactive commands or simulated STM32 frames from USB Serial Monitor.
 * Accepts LF, CR, or CRLF line endings from Serial Monitor.
 */
void pollUsbSerialCommands() {
  static bool lastWasCr = false;

  while (Serial.available() > 0) {
    char c = (char)Serial.read();

    if (c == '\n' && lastWasCr) {
      lastWasCr = false;
      continue;
    }
    lastWasCr = (c == '\r');

    if (c == '\r' || c == '\n') {
      usbRxBuf[usbRxLen] = '\0';
      trimInPlace(usbRxBuf);
      usbRxLen = 0;

      if (usbRxBuf[0] == '\0' || strcmp(usbRxBuf, "?") == 0 ||
          strcmp(usbRxBuf, "help") == 0 || strcmp(usbRxBuf, "HELP") == 0) {
        printUartBanner();
      } else if (strlen(usbRxBuf) == 1 && sendStm32Command(usbRxBuf[0])) {
        // Single-byte command forwarded to STM32
      } else {
        // Treat longer line from Serial Monitor as a mock STM32 frame to test parser
        handleParsedMessage(usbRxBuf, "SIM");
      }
    } else if (usbRxLen < sizeof(usbRxBuf) - 1) {
      usbRxBuf[usbRxLen++] = c;
    }
  }
}

// ============================================================================
// Arduino Entry Points
// ============================================================================
void setup() {
  Serial.begin(115200);

  unsigned long serialWaitStart = millis();
  while (!Serial && (millis() - serialWaitStart < 3000UL)) {
    delay(10);
  }

  Serial1.setRxBufferSize(512);
  Serial1.begin(STM32_UART_BAUD, SERIAL_8N1, STM32_UART_RX_PIN, STM32_UART_TX_PIN);

  printUartBanner();
  serialWasOpen = (bool)Serial;
}

void loop() {
  bool serialOpenNow = (bool)Serial;
  if (serialOpenNow && !serialWasOpen) {
    delay(100);
    printUartBanner();
  }
  serialWasOpen = serialOpenNow;

  pollStm32Uart();
  pollUsbSerialCommands();
}
