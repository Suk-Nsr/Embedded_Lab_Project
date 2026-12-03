// ParcelGuard dashboard configuration
//
// 1) Create a Firebase project -> Build -> Realtime Database (start in test mode, region asia-southeast1)
// 2) Project settings -> Your apps -> Web app -> copy the config object below
// 3) Leave apiKey empty to run in MOCK mode (no hardware / no cloud needed)
//
// You can also force mock mode with ?mock=1 in the URL.

export const firebaseConfig = {
  apiKey: "AIzaSyC3OHgBD05mmC9CwoNayYAu1vNhn8b48j8",
  authDomain: "iot-bridge-and-cloud.firebaseapp.com",
  databaseURL: "https://iot-bridge-and-cloud-default-rtdb.asia-southeast1.firebasedatabase.app", // e.g. https://parcelguard-xxxx-default-rtdb.asia-southeast1.firebasedatabase.app
  projectId: "iot-bridge-and-cloud",
  appId: "1:621473162552:web:2ad8185b1d1c282d580dcd",
};

// Root path in Realtime Database (see ../SCHEMA.md)
export const DB_ROOT = "parcelguard";

// STM32 sends a heartbeat every 3 s -> mark device offline if nothing arrives for this long
export const OFFLINE_AFTER_MS = 10000;

// How many events to show in the log
export const EVENT_LIMIT = 20;
