/**
 * ParcelGuard — Task 16: Wi-Fi Connection & Auto-Reconnect Routine
 * Target Board : NodeMCU ESP32-S3 (ESP32-S3 N16R8)
 *
 * Non-blocking Wi-Fi manager using millis() so future tasks (T18-T20:
 * Serial1 UART parsing and Firebase sync) never miss STM32 messages.
 */

#include <WiFi.h>
#include <string.h>

// Wi-Fi credentials (WIFI_SSID, WIFI_PASSWORD) live in secrets.h (gitignored).
// If secrets.h does not exist yet, copy secrets.example.h -> secrets.h.
#include "secrets.h"

// ============================================================================
// Configuration — ESP32-S3 only supports 2.4 GHz 802.11 b/g/n networks
// ============================================================================
static const char* WIFI_HOSTNAME = "ParcelGuard-ESP32S3";

// Reconnect & status logging intervals (milliseconds)
static const unsigned long WIFI_RETRY_INTERVAL_MS      = 10000UL;
static const unsigned long WIFI_CONNECTING_LOG_MS      = 2000UL;
static const unsigned long WIFI_STATUS_LOG_INTERVAL_MS = 5000UL;

// ============================================================================
// Wi-Fi State Tracking
// ============================================================================
static bool          wifiWasConnected       = false;
static bool          serialWasOpen          = false;
static unsigned long lastReconnectAttemptMs = 0;
static unsigned long lastStatusLogMs        = 0;
static unsigned long reconnectCount         = 0;

/**
 * Convert wl_status_t to a readable label for Serial Monitor diagnostics.
 */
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

/**
 * Print banner and current connection details to Serial Monitor.
 */
void printWiFiStatusBanner() {
  Serial.println();
  Serial.println(F("========================================"));
  Serial.println(F(" ParcelGuard ESP32-S3 — Wi-Fi Bridge"));
  Serial.println(F("========================================"));
  Serial.printf("[WiFi] MAC Address : %s\n", WiFi.macAddress().c_str());

  if (strcmp(WIFI_SSID, "YOUR_WIFI_SSID") == 0) {
    Serial.println(F("[WiFi] WARNING: Edit secrets.h with your real Wi-Fi SSID & password!"));
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[WiFi] Connected to \"%s\"\n", WIFI_SSID);
    Serial.printf("[WiFi] IP Address  : %s\n", WiFi.localIP().toString().c_str());
    Serial.printf("[WiFi] Gateway     : %s\n", WiFi.gatewayIP().toString().c_str());
    Serial.printf("[WiFi] RSSI        : %d dBm\n", (int)WiFi.RSSI());
  } else {
    Serial.printf("[WiFi] Connecting to \"%s\" (status: %s)...\n",
                  WIFI_SSID,
                  wifiStatusToString(WiFi.status()));
  }
}

/**
 * Initialize Wi-Fi in Station (STA) mode and start the first connection attempt.
 */
void initWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);       // Avoid extra NVS flash writes on each boot
  WiFi.setAutoReconnect(true);  // Enable driver-level auto-reconnect
  WiFi.setSleep(false);         // Keep Wi-Fi responsive for upcoming Firebase stream
  WiFi.setHostname(WIFI_HOSTNAME);

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  wifiWasConnected       = false;
  lastReconnectAttemptMs = millis();
  lastStatusLogMs        = millis();

  printWiFiStatusBanner();
}

/**
 * Non-blocking Wi-Fi monitor & auto-reconnect handler.
 * Call every iteration of loop(). Returns true when Wi-Fi is connected.
 */
bool maintainWiFi() {
  wl_status_t status = WiFi.status();
  unsigned long now  = millis();

  if (status == WL_CONNECTED) {
    if (!wifiWasConnected) {
      wifiWasConnected = true;
      lastStatusLogMs  = now;

      Serial.println(F("[WiFi] Connected!"));
      Serial.printf("[WiFi] IP Address  : %s\n", WiFi.localIP().toString().c_str());
      Serial.printf("[WiFi] Gateway     : %s\n", WiFi.gatewayIP().toString().c_str());
      Serial.printf("[WiFi] RSSI        : %d dBm\n", (int)WiFi.RSSI());
    } else if (now - lastStatusLogMs >= WIFI_STATUS_LOG_INTERVAL_MS) {
      lastStatusLogMs = now;
      Serial.printf("[WiFi] Online | IP: %s | RSSI: %d dBm | Reconnects: %lu\n",
                    WiFi.localIP().toString().c_str(),
                    (int)WiFi.RSSI(),
                    reconnectCount);
    }
    return true;
  }

  // Handle transition from connected -> disconnected
  if (wifiWasConnected) {
    wifiWasConnected = false;
    Serial.printf("[WiFi] Disconnected (%s). Starting auto-reconnect...\n",
                  wifiStatusToString(status));
  }

  // Periodically restart connection cleanly if still offline (non-blocking)
  if (now - lastReconnectAttemptMs >= WIFI_RETRY_INTERVAL_MS) {
    lastReconnectAttemptMs = now;
    reconnectCount++;

    Serial.printf("[WiFi] Reconnect attempt #%lu (current status: %s)...\n",
                  reconnectCount,
                  wifiStatusToString(status));

    WiFi.disconnect(false);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    lastStatusLogMs = now;
  } else if (now - lastStatusLogMs >= WIFI_CONNECTING_LOG_MS) {
    lastStatusLogMs = now;
    Serial.printf("[WiFi] Waiting for \"%s\" (status: %s)...\n",
                  WIFI_SSID,
                  wifiStatusToString(status));
  }

  return false;
}

/**
 * Helper for other modules (T19/T20) to check connectivity before cloud I/O.
 */
bool isWiFiConnected() {
  return WiFi.status() == WL_CONNECTED;
}

// ============================================================================
// Arduino Entry Points
// ============================================================================
void setup() {
  Serial.begin(115200);

  // Bounded wait for ESP32-S3 USB CDC Serial Monitor (max 3 s so headless boot never hangs)
  unsigned long serialWaitStart = millis();
  while (!Serial && (millis() - serialWaitStart < 3000UL)) {
    delay(10);
  }

  initWiFi();
  serialWasOpen = (bool)Serial;
}

void loop() {
  // Reprint banner automatically when Serial Monitor opens late on USB CDC
  bool serialOpenNow = (bool)Serial;
  if (serialOpenNow && !serialWasOpen) {
    delay(100);
    printWiFiStatusBanner();
  }
  serialWasOpen = serialOpenNow;

  // Or press Enter in Serial Monitor anytime to print the banner & status on demand
  if (Serial.available() > 0) {
    while (Serial.available() > 0) {
      Serial.read();
    }
    printWiFiStatusBanner();
  }

  bool connected = maintainWiFi();

  // Future integration hooks (Tasks 18-20):
  // 1. Read and parse STM32 UART lines from Serial1 (always runs, even if offline)
  // 2. If (connected) { publish status/events & handle commands from Firebase }
  (void)connected;
}
