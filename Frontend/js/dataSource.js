// Data layer: the ONLY file that talks to the cloud.
// Both sources expose the same interface, so the UI never cares which one is active.
//
//   const ds = await createDataSource({ onStatus, onEvents, onAck, onConnection });
//   ds.mode                -> "mock" | "firebase"
//   ds.sendCommand("M")    -> "M" mute | "T" trigger siren | "R" clear parcel
//   ds.simulate            -> mock-only helpers (dropParcel, knock, removeParcel, toggleDevice)
//   ds.now()               -> current time aligned with the data source clock (ms)

import { firebaseConfig, DB_ROOT, EVENT_LIMIT } from "./config.js";

const FIREBASE_VERSION = "10.12.2";

export async function createDataSource(handlers) {
  const forceMock = new URLSearchParams(location.search).has("mock");
  if (forceMock || !firebaseConfig.apiKey) return createMockSource(handlers);
  try {
    return await createFirebaseSource(handlers);
  } catch (err) {
    console.error("[ParcelGuard] Firebase init failed, falling back to mock:", err);
    handlers.onError?.("Could not connect to Firebase — running in demo mode.");
    return createMockSource(handlers);
  }
}

const newId = () => Date.now().toString(36) + Math.random().toString(36).slice(2, 7);

/* ------------------------------------------------------------------ */
/* Firebase Realtime Database                                          */
/* ------------------------------------------------------------------ */
async function createFirebaseSource({ onStatus, onEvents, onAck, onConnection, onCommand }) {
  const base = `https://www.gstatic.com/firebasejs/${FIREBASE_VERSION}`;
  const { initializeApp } = await import(`${base}/firebase-app.js`);
  const { getDatabase, ref, onValue, set, query, limitToLast, serverTimestamp } =
    await import(`${base}/firebase-database.js`);

  const app = initializeApp(firebaseConfig);
  const db = getDatabase(app);
  let serverOffset = 0;

  onValue(ref(db, ".info/serverTimeOffset"), (s) => (serverOffset = s.val() || 0));
  onValue(ref(db, ".info/connected"), (s) => onConnection?.(s.val() === true));

  onValue(ref(db, `${DB_ROOT}/status`), (s) => onStatus(s.val()));

  onValue(query(ref(db, `${DB_ROOT}/events`), limitToLast(EVENT_LIMIT)), (s) => {
    const list = [];
    s.forEach((child) => {
      list.push({ id: child.key, ...child.val() });
    });
    onEvents(list.reverse()); // newest first
  });

  onValue(ref(db, `${DB_ROOT}/commandAck`), (s) => {
    if (s.val()) onAck?.(s.val());
  });

  // Last command sent from ANY phone — lets the UI tell a panic siren from a real tamper alarm
  onValue(ref(db, `${DB_ROOT}/command`), (s) => {
    if (s.val()) onCommand?.(s.val());
  });

  return {
    mode: "firebase",
    now: () => Date.now() + serverOffset,
    async sendCommand(cmd) {
      const id = newId();
      await set(ref(db, `${DB_ROOT}/command`), { cmd, id, ts: serverTimestamp() });
      return id;
    },
    simulate: null,
  };
}

/* ------------------------------------------------------------------ */
/* Mock source — mirrors STM32 firmware behaviour (main.c)            */
/* ------------------------------------------------------------------ */
function createMockSource({ onStatus, onEvents, onAck, onConnection, onCommand }) {
  const state = { parcel: 0, vibration: 0, alarm: 0, updatedAt: Date.now() };
  const events = [];
  let deviceOnline = true;

  const emitStatus = () => onStatus({ ...state });
  const pushEvent = (type) => {
    events.unshift({ id: newId(), type, parcel: state.parcel, alarm: state.alarm, ts: Date.now() });
    events.length = Math.min(events.length, EVENT_LIMIT);
    onEvents([...events]);
  };
  const touch = () => (state.updatedAt = Date.now());

  // Heartbeat every 3 s, like the firmware
  setInterval(() => {
    if (!deviceOnline) return;
    touch();
    emitStatus();
  }, 3000);

  setTimeout(() => {
    onConnection?.(true);
    pushEvent("BOOT");
    emitStatus();
  }, 200);

  return {
    mode: "mock",
    now: () => Date.now(),
    async sendCommand(cmd) {
      const id = newId();
      onCommand?.({ cmd, id, ts: Date.now() });
      setTimeout(() => {
        if (!deviceOnline) return; // no ack if the box is offline
        if (cmd === "M") state.alarm = 0;
        if (cmd === "T") state.alarm = 1;
        if (cmd === "R" && state.parcel) {
          state.parcel = 0;
          pushEvent("PARCEL_OUT");
        }
        touch();
        emitStatus();
        onAck?.(id);
      }, 350);
      return id;
    },
    simulate: {
      dropParcel() {
        if (!deviceOnline || state.parcel) return;
        state.parcel = 1;
        touch();
        pushEvent("PARCEL_IN");
        emitStatus();
      },
      removeParcel() {
        if (!deviceOnline || !state.parcel) return;
        state.parcel = 0;
        touch();
        pushEvent("PARCEL_OUT");
        emitStatus();
      },
      knock() {
        if (!deviceOnline) return;
        state.vibration = 1;
        state.alarm = 1;
        touch();
        pushEvent("TAMPER_DETECTED");
        emitStatus();
        setTimeout(() => {
          state.vibration = 0;
          emitStatus();
        }, 1500);
      },
      toggleDevice() {
        deviceOnline = !deviceOnline;
        return deviceOnline;
      },
    },
  };
}
