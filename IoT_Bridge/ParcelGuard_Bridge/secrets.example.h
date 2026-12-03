#pragma once

// Copy this file to "secrets.h" in the same folder and fill in your values.
static const char* WIFI_SSID     = "YOUR_WIFI_SSID";
static const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

// Copy from Firebase Console -> Build -> Realtime Database -> Data tab
// Example: "https://parcelguard-xxxx-default-rtdb.asia-southeast1.firebasedatabase.app"
static const char* FIREBASE_DATABASE_URL =
  "https://YOUR-PROJECT-ID-default-rtdb.asia-southeast1.firebasedatabase.app";

// Leave empty "" when using the test-mode rules from Frontend/SCHEMA.md.
static const char* FIREBASE_AUTH_TOKEN = "";
