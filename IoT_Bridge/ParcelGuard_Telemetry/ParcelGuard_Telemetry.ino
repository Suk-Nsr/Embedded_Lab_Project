/**
 * ParcelGuard — Task 19: Cloud Data Ingestion (Wi-Fi + UART Parser + Firebase Telemetry)
 * Target Board : NodeMCU ESP32-S3 (ESP32-S3 N16R8)
 *
 * Combines:
 *   - T16: Non-blocking Wi-Fi & auto-reconnect
 *   - T18: STM32 Serial1 UART parser (GPIO 18 RX1 / GPIO 17 TX1 @ 115200 8-N-1)
 *   - T19: Firebase Realtime Database REST telemetry publish (/parcelguard/status & /events)
 *
 * No external Firebase library required — uses built-in WiFiClientSecure + HTTPClient.
 *
 * Data Contract (Frontend/SCHEMA.md):
 *   - PATCH /parcelguard/status.json
 *       { "parcel": 0|1, "vibration": 0|1, "alarm": 0|1, "updatedAt": {".sv":"timestamp"} }
 *       (on BOOT line: updates "updatedAt" only)
 *   - POST  /parcelguard/events.json  (Firebase auto push ID)
 *       { "type": "BOOT"|"PARCEL_IN"|"PARCEL_OUT"|"TAMPER_DETECTED",
 *         "parcel": 0|1, "alarm": 0|1, "ts": {".sv":"timestamp"} }
 *
 * Interactive Serial Monitor (115200 baud, Newline):
 *   - Paste any STM32 frame (e.g. "EVENT: PARCEL_IN | P:1,V:0,A:0") to test
 *     both UART parsing AND live Firebase publishing without STM32 attached.
 *   - Type M, T, or R to forward a 1-byte command to STM32 over Serial1.
 *   - Type ? to print status banner.
 */

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "secrets.h"

// ============================================================================
// Pin, Timing & Buffer Configuration
// ============================================================================
static const int      STM32_UART_RX_PIN  = 18;
static const int      STM32_UART_TX_PIN  = 17;
static const uint32_t STM32_UART_BAUD    = 115200;
static const size_t   UART_LINE_BUF_SIZE = 128;

static const char* WIFI_HOSTNAME = "ParcelGuard-ESP32S3";

static const unsigned long WIFI_RETRY_INTERVAL_MS      = 10000UL;
static const unsigned long WIFI_CONNECTING_LOG_MS      = 2000UL;
static const unsigned long WIFI_STATUS_LOG_INTERVAL_MS = 15000UL;

// STM32 EXTI vibration debounces at 200 ms; throttle burst uploads so HTTPS doesn't backlog
static const unsigned long TAMPER_STATUS_THROTTLE_MS = 1000UL;
static const unsigned long TAMPER_EVENT_THROTTLE_MS  = 3000UL;

// ============================================================================
// Parsed Message & Bridge State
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

struct BridgeStats {
  int           parcel;
  int           vibration;
  int           alarm;
  uint32_t      rxCount;
  uint32_t      parseErrors;
  uint32_t      fbOkCount;
  uint32_t      fbErrCount;
  unsigned long lastTamperStatusMs;
  unsigned long lastTamperEventMs;
  bool          hasPublishedStatus;
  int           lastPubParcel;
  int           lastPubVibration;
  int           lastPubAlarm;
};

// ============================================================================
// Runtime Globals
// ============================================================================
static char   uartRxBuf[UART_LINE_BUF_SIZE];
static size_t uartRxLen      = 0;
static bool   uartRxOverflow = false;

static char   usbRxBuf[UART_LINE_BUF_SIZE];
static size_t usbRxLen = 0;

static bool          wifiWasConnected       = false;
static bool          serialWasOpen          = false;
static unsigned long lastReconnectAttemptMs = 0;
static unsigned long lastWifiLogMs          = 0;
static unsigned long reconnectCount         = 0;

static BridgeStats stats = { 0, 0, 0, 0, 0, 0, 0, 0, 0, false, -1, -1, -1 };

static WiFiClientSecure fbClient;
static HTTPClient       fbHttp;

// ============================================================================
// Helpers
// ============================================================================
static const char* wifiStatusToString(wl_status_t status) {
  switch (status) {
    case WL_IDLE_STATUS:     return "IDLE";
    case WL_NO_SSID_AVAIL:   return "NO_SSID_AVAIL (check SSID or 2.4GHz)";
    case WL_SCAN_COMPLETED:  return "SCAN_COMPLETED";
    case WL_CONNECTED:       return "CONNECTED";
    case WL_CONNECT_FAILED:  return "CONNECT_FAILED (check password)";
    case WL_CONNECTION_LOST: return "CONNECTION_LOST";
    case WL_DISCONNECTED:    return "DISCONNECTED";
    default:                 return "UNKNOWN";
  }
}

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

static bool isFirebaseConfigured() {
  return FIREBASE_DATABASE_URL[0] != '\0' &&
         strstr(FIREBASE_DATABASE_URL, "YOUR-PROJECT-ID") == nullptr;
}

static void buildFirebaseUrl(const char* path, char* out, size_t outSize) {
  size_t baseLen = strlen(FIREBASE_DATABASE_URL);
  while (baseLen > 0 && FIREBASE_DATABASE_URL[baseLen - 1] == '/') {
    baseLen--;
  }

  if (FIREBASE_AUTH_TOKEN[0] != '\0') {
    snprintf(out, outSize, "%.*s%s?auth=%s",
             (int)baseLen, FIREBASE_DATABASE_URL, path, FIREBASE_AUTH_TOKEN);
  } else {
    snprintf(out, outSize, "%.*s%s",
             (int)baseLen, FIREBASE_DATABASE_URL, path);
  }
}

// ============================================================================
// Banner & Wi-Fi (Task 16)
// ============================================================================
void printBridgeBanner() {
  Serial.println();
  Serial.println(F("===================================================="));
  Serial.println(F(" ParcelGuard ESP32-S3 — Task 19 Telemetry Bridge"));
  Serial.println(F("===================================================="));
  Serial.printf("[UART1] RX=GPIO %d, TX=GPIO %d @ %lu bps\n",
                STM32_UART_RX_PIN, STM32_UART_TX_PIN, (unsigned long)STM32_UART_BAUD);

  if (strcmp(WIFI_SSID, "YOUR_WIFI_SSID") == 0) {
    Serial.println(F("[WiFi] WARNING: Set WIFI_SSID and WIFI_PASSWORD in secrets.h"));
  }
  if (!isFirebaseConfigured()) {
    Serial.println(F("[FB]   WARNING: Set FIREBASE_DATABASE_URL in secrets.h"));
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[WiFi] Connected \"%s\" | IP: %s | RSSI: %d dBm\n",
                  WIFI_SSID, WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
  } else {
    Serial.printf("[WiFi] Connecting \"%s\" (status: %s)...\n",
                  WIFI_SSID, wifiStatusToString(WiFi.status()));
  }

  Serial.printf("[State] P=%d V=%d A=%d | uartRx=%lu errs=%lu | fbOk=%lu fbErr=%lu\n",
                stats.parcel, stats.vibration, stats.alarm,
                (unsigned long)stats.rxCount, (unsigned long)stats.parseErrors,
                (unsigned long)stats.fbOkCount, (unsigned long)stats.fbErrCount);
  Serial.println(F("[Help] Send M/T/R to STM32, paste mock STM32 frame, or ? for status."));
}

void initWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
  WiFi.setHostname(WIFI_HOSTNAME);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  wifiWasConnected       = false;
  lastReconnectAttemptMs = millis();
  lastWifiLogMs          = millis();
}

bool maintainWiFi() {
  wl_status_t status = WiFi.status();
  unsigned long now  = millis();

  if (status == WL_CONNECTED) {
    if (!wifiWasConnected) {
      wifiWasConnected = true;
      lastWifiLogMs    = now;
      Serial.printf("[WiFi] Connected! IP: %s | RSSI: %d dBm\n",
                    WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
    } else if (now - lastWifiLogMs >= WIFI_STATUS_LOG_INTERVAL_MS) {
      lastWifiLogMs = now;
      Serial.printf("[WiFi] Online | IP: %s | RSSI: %d dBm | Reconnects: %lu\n",
                    WiFi.localIP().toString().c_str(), (int)WiFi.RSSI(), reconnectCount);
    }
    return true;
  }

  if (wifiWasConnected) {
    wifiWasConnected = false;
    Serial.printf("[WiFi] Disconnected (%s). Auto-reconnecting...\n",
                  wifiStatusToString(status));
  }

  if (now - lastReconnectAttemptMs >= WIFI_RETRY_INTERVAL_MS) {
    lastReconnectAttemptMs = now;
    reconnectCount++;
    Serial.printf("[WiFi] Reconnect attempt #%lu (%s)...\n",
                  reconnectCount, wifiStatusToString(status));
    WiFi.disconnect(false);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    lastWifiLogMs = now;
  } else if (now - lastWifiLogMs >= WIFI_CONNECTING_LOG_MS) {
    lastWifiLogMs = now;
    Serial.printf("[WiFi] Waiting for \"%s\" (status: %s)...\n",
                  WIFI_SSID, wifiStatusToString(status));
  }

  return false;
}

// ============================================================================
// Firebase Telemetry Publish (Task 19)
// ============================================================================
void initFirebase() {
  fbClient.setInsecure();
  fbHttp.setReuse(true);
  fbHttp.setConnectTimeout(4000);
  fbHttp.setTimeout(4000);
}

bool firebaseRequest(const char* method, const char* path, char* jsonBody) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.printf("[FB] Skip %s %s (Wi-Fi offline)\n", method, path);
    return false;
  }
  if (!isFirebaseConfigured()) {
    Serial.println(F("[FB] Skip publish — set FIREBASE_DATABASE_URL in secrets.h"));
    return false;
  }

  char url[256];
  buildFirebaseUrl(path, url, sizeof(url));

  if (!fbHttp.begin(fbClient, url)) {
    stats.fbErrCount++;
    Serial.printf("[FB] HTTP begin failed for %s\n", path);
    return false;
  }

  fbHttp.setReuse(true);
  fbHttp.addHeader("Content-Type", "application/json");

  size_t bodyLen = strlen(jsonBody);
  int httpCode = (strcmp(method, "POST") == 0)
                   ? fbHttp.POST((uint8_t*)jsonBody, bodyLen)
                   : fbHttp.sendRequest(method, (uint8_t*)jsonBody, bodyLen);

  if (httpCode >= 200 && httpCode < 300) {
    String resp = fbHttp.getString();
    fbHttp.end();
    stats.fbOkCount++;
    Serial.printf("[FB] %s %s -> %d | %s\n", method, path, httpCode, resp.c_str());
    return true;
  }

  stats.fbErrCount++;
  if (httpCode > 0) {
    String resp = fbHttp.getString();
    Serial.printf("[FB] ERROR %s %s -> HTTP %d | %s\n",
                  method, path, httpCode, resp.c_str());
    fbHttp.end();
  } else {
    Serial.printf("[FB] ERROR %s %s -> %s\n",
                  method, path, fbHttp.errorToString(httpCode).c_str());
    // Reset stale TLS keep-alive socket after transport failure
    fbHttp.setReuse(false);
    fbHttp.end();
    fbClient.stop();
    fbHttp.setReuse(true);
  }
  return false;
}

bool publishStatusHeartbeatOnly() {
  char body[64];
  snprintf(body, sizeof(body), "{\"updatedAt\":{\".sv\":\"timestamp\"}}");
  return firebaseRequest("PATCH", "/parcelguard/status.json", body);
}

bool publishStatusFull(int parcel, int vibration, int alarm) {
  char body[128];
  snprintf(body, sizeof(body),
           "{\"parcel\":%d,\"vibration\":%d,\"alarm\":%d,\"updatedAt\":{\".sv\":\"timestamp\"}}",
           parcel, vibration, alarm);
  bool ok = firebaseRequest("PATCH", "/parcelguard/status.json", body);
  if (ok) {
    stats.hasPublishedStatus = true;
    stats.lastPubParcel      = parcel;
    stats.lastPubVibration   = vibration;
    stats.lastPubAlarm       = alarm;
  }
  return ok;
}

bool publishEvent(const char* eventType, int parcel, int alarm) {
  char body[128];
  snprintf(body, sizeof(body),
           "{\"type\":\"%s\",\"parcel\":%d,\"alarm\":%d,\"ts\":{\".sv\":\"timestamp\"}}",
           eventType, parcel, alarm);
  return firebaseRequest("POST", "/parcelguard/events.json", body);
}

void publishTelemetryToFirebase(const ParcelGuardMessage& msg) {
  unsigned long now = millis();

  if (msg.kind == MSG_BOOT) {
    // Per SCHEMA.md: on BOOT update status/updatedAt only and push BOOT event
    publishStatusHeartbeatOnly();
    publishEvent("BOOT", 0, 0);
    return;
  }

  if (msg.kind == MSG_HEARTBEAT) {
    publishStatusFull(msg.parcel, msg.vibration, msg.alarm);
    return;
  }

  if (msg.kind == MSG_ALERT && strcmp(msg.eventName, "TAMPER_DETECTED") == 0) {
    // STM32 debounces vibration at 200 ms; avoid flooding HTTPS during continuous shaking
    bool stateChanged = !stats.hasPublishedStatus ||
                        stats.lastPubParcel != msg.parcel ||
                        stats.lastPubVibration != msg.vibration ||
                        stats.lastPubAlarm != msg.alarm;

    if (stateChanged || (now - stats.lastTamperStatusMs >= TAMPER_STATUS_THROTTLE_MS)) {
      if (publishStatusFull(msg.parcel, msg.vibration, msg.alarm)) {
        stats.lastTamperStatusMs = now;
      }
    }

    if (stats.lastTamperEventMs == 0 ||
        (now - stats.lastTamperEventMs >= TAMPER_EVENT_THROTTLE_MS)) {
      if (publishEvent("TAMPER_DETECTED", msg.parcel, msg.alarm)) {
        stats.lastTamperEventMs = now;
      }
    } else {
      Serial.println(F("[FB] Throttled duplicate TAMPER_DETECTED event push"));
    }
    return;
  }

  // MSG_EVENT (PARCEL_IN, PARCEL_OUT) or any other alert
  publishStatusFull(msg.parcel, msg.vibration, msg.alarm);
  publishEvent(msg.eventName, msg.parcel, msg.alarm);
}

// ============================================================================
// UART Protocol Parser & Command Relay (Task 18)
// ============================================================================
bool parseStm32Line(const char* rawLine, ParcelGuardMessage* out) {
  if (!rawLine || !out) return false;

  memset(out, 0, sizeof(*out));
  out->kind = MSG_UNKNOWN;

  char line[UART_LINE_BUF_SIZE];
  strncpy(line, rawLine, sizeof(line) - 1);
  line[sizeof(line) - 1] = '\0';
  trimInPlace(line);

  if (line[0] == '\0') return false;

  if (strcmp(line, "ParcelGuard STM32 Ready!") == 0) {
    out->kind = MSG_BOOT;
    strncpy(out->eventName, "BOOT", sizeof(out->eventName) - 1);
    out->hasState = false;
    return true;
  }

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

void handleParsedMessage(const char* rawLine, const char* sourceTag) {
  ParcelGuardMessage msg;
  if (!parseStm32Line(rawLine, &msg)) {
    stats.parseErrors++;
    Serial.printf("[%s] Ignored invalid line: \"%s\"\n", sourceTag, rawLine);
    return;
  }

  stats.rxCount++;
  if (msg.kind == MSG_BOOT) {
    stats.parcel    = 0;
    stats.vibration = 0;
    stats.alarm     = 0;
  } else if (msg.hasState) {
    stats.parcel    = msg.parcel;
    stats.vibration = msg.vibration;
    stats.alarm     = msg.alarm;
  }

  Serial.printf("[%s] %s%s%s | P=%d V=%d A=%d\n",
                sourceTag,
                msgKindToString(msg.kind),
                msg.eventName[0] ? ":" : "",
                msg.eventName,
                stats.parcel, stats.vibration, stats.alarm);

  publishTelemetryToFirebase(msg);
}

bool sendStm32Command(char rawCmd) {
  char cmd = (char)toupper((unsigned char)rawCmd);
  if (cmd != 'M' && cmd != 'T' && cmd != 'R') {
    return false;
  }
  Serial1.write((uint8_t)cmd);
  Serial.printf("[TX -> STM32] Sent 1-byte command '%c'\n", cmd);
  return true;
}

void pollStm32Uart() {
  while (Serial1.available() > 0) {
    char c = (char)Serial1.read();
    if (c == '\r') continue;

    if (c == '\n') {
      if (uartRxOverflow) {
        uartRxOverflow = false;
        uartRxLen      = 0;
        stats.parseErrors++;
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
        printBridgeBanner();
      } else if (strlen(usbRxBuf) == 1 && sendStm32Command(usbRxBuf[0])) {
        // Single-byte command forwarded to STM32
      } else {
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

  initFirebase();
  initWiFi();
  printBridgeBanner();
  serialWasOpen = (bool)Serial;
}

void loop() {
  bool serialOpenNow = (bool)Serial;
  if (serialOpenNow && !serialWasOpen) {
    delay(100);
    printBridgeBanner();
  }
  serialWasOpen = serialOpenNow;

  maintainWiFi();
  pollStm32Uart();
  pollUsbSerialCommands();
}
