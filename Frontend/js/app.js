import { createDataSource } from "./dataSource.js";
import { OFFLINE_AFTER_MS } from "./config.js";

const $ = (id) => document.getElementById(id);

const COMMANDS = { M: "Mute Siren", T: "Panic Siren", R: "Parcel Collected" };

const EVENT_INFO = {
  PARCEL_IN: { label: "Parcel delivered", cls: "ev-in" },
  PARCEL_OUT: { label: "Parcel collected", cls: "ev-out" },
  TAMPER_DETECTED: { label: "Tampering detected", cls: "ev-tamper" },
  BOOT: { label: "Box powered on", cls: "" },
  PANIC: { label: "Panic siren (from app)", cls: "ev-tamper" },
};

const COLLAPSED_EVENTS = 3;

let ds;
let status = null;
let events = [];
let cloudConnected = false;
let showAllEvents = false;
let lastPanic = null; // { cmd: "T", id, ts } — last panic command sent from any phone
let pendingCmd = null; // { id, cmd, timer }

/* ---------------- helpers ---------------- */
const fmtTime = (ts) =>
  ts ? new Date(ts).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", hour12: false }) : "—";

function fmtDuration(ts) {
  if (!ts) return "";
  const s = Math.max(0, Math.round((ds.now() - ts) / 1000));
  if (s < 5) return "just now";
  if (s < 60) return `${s}s ago`;
  const m = Math.floor(s / 60);
  if (m < 60) return `${m} min ago`;
  return `${Math.floor(m / 60)} h ago`;
}

const lastEvent = (type) => events.find((e) => e.type === type);

// The STM32 only reports A:1, so work out WHY the siren is on:
// whichever came last — a tamper event from the box, or a "T" command from the app.
function alarmCause() {
  const tamper = lastEvent("TAMPER_DETECTED");
  const panicTs = lastPanic?.ts ?? null;
  if (panicTs && (!tamper || panicTs > tamper.ts)) return { type: "panic", ts: panicTs };
  return { type: "tamper", ts: tamper?.ts };
}

// Box events + the latest panic command, newest first
function displayEvents() {
  const list = [...events];
  if (lastPanic?.ts) {
    list.push({ id: `cmd-${lastPanic.id}`, type: "PANIC", ts: lastPanic.ts });
    list.sort((a, b) => (b.ts || 0) - (a.ts || 0));
  }
  return list;
}

function setTileState(tile, state) {
  tile.classList.remove("is-ok", "is-bad");
  if (state) tile.classList.add(`is-${state}`);
}

function toast(msg) {
  const t = $("toast");
  t.textContent = msg;
  t.classList.add("show");
  clearTimeout(toast._t);
  toast._t = setTimeout(() => t.classList.remove("show"), 2200);
}

const isDeviceOnline = () =>
  cloudConnected && status?.updatedAt && ds.now() - status.updatedAt < OFFLINE_AFTER_MS;

/* ---------------- render ---------------- */
function renderParcel() {
  if (!status) return;
  const tile = $("parcelCard");
  if (status.parcel) {
    const ev = lastEvent("PARCEL_IN");
    setTileState(tile, "ok");
    $("parcelText").textContent = "In the box";
    $("parcelMeta").textContent = ev ? `since ${fmtTime(ev.ts)}` : "delivered";
  } else {
    const ev = lastEvent("PARCEL_OUT");
    setTileState(tile, null);
    $("parcelText").textContent = "Empty";
    $("parcelMeta").textContent = ev ? `collected ${fmtTime(ev.ts)}` : "ready for delivery";
  }
}

function renderSecurity() {
  if (!status) return;
  const tile = $("securityCard");
  const alarm = !!status.alarm;

  if (alarm) {
    const cause = alarmCause();
    const at = cause.ts ? fmtTime(cause.ts) : null;
    setTileState(tile, "bad");
    if (cause.type === "panic") {
      $("securityText").textContent = "Panic siren";
      $("securityMeta").textContent = at ? `from app · ${at}` : "from app";
      $("alertTitle").textContent = "Panic Siren On";
      $("alertDetail").textContent = at
        ? `You sounded the siren from the app at ${at}.`
        : "The siren was sounded from the app.";
      document.title = "🔔 Panic siren — ParcelGuard";
    } else {
      $("securityText").textContent = "Alarm on";
      $("securityMeta").textContent = at ? `since ${at}` : "siren sounding";
      $("alertTitle").textContent = "Tampering Detected";
      $("alertDetail").textContent = at
        ? `Box was shaken at ${at}. Siren is on.`
        : "The siren is sounding on the box.";
      document.title = "⚠ Tampering — ParcelGuard";
    }
  } else {
    const ev = lastEvent("TAMPER_DETECTED");
    setTileState(tile, "ok");
    $("securityText").textContent = "Secure";
    $("securityMeta").textContent = ev ? `last alert ${fmtTime(ev.ts)}` : "no tampering";
    document.title = "ParcelGuard";
  }
  $("alertBanner").hidden = !alarm;
}

function renderDevice() {
  const online = isDeviceOnline();
  const pill = $("devicePill");

  if (!cloudConnected) {
    pill.className = "pill pill-bad";
    $("deviceText").textContent = "No internet";
  } else if (online) {
    pill.className = "pill pill-ok";
    $("deviceText").textContent = "Online";
  } else {
    pill.className = status ? "pill pill-bad" : "pill pill-muted";
    $("deviceText").textContent = status ? "Offline" : "Connecting";
  }

  // Offline banner only once we've heard from the box before
  const showOffline = !!status && !online;
  $("offlineBanner").hidden = !showOffline;
  if (showOffline) {
    $("offlineDetail").textContent = !cloudConnected
      ? "Your phone lost its internet connection."
      : `Last seen ${fmtTime(status.updatedAt)} (${fmtDuration(status.updatedAt)}). Status may be out of date.`;
  }
}

function renderEvents() {
  const list = $("eventList");
  const toggle = $("toggleEvents");
  const all = displayEvents();
  toggle.hidden = all.length <= COLLAPSED_EVENTS;
  toggle.textContent = showAllEvents ? "Show less" : "See all";

  if (!all.length) {
    list.innerHTML = '<li class="empty">No events yet</li>';
    return;
  }
  const shown = showAllEvents ? all : all.slice(0, COLLAPSED_EVENTS);
  list.replaceChildren(
    ...shown.map((e) => {
      const info = EVENT_INFO[e.type] || { label: e.type, cls: "" };
      const li = document.createElement("li");
      li.className = info.cls;
      li.innerHTML = '<span class="ev-dot"></span><span class="ev-label"></span><span class="ev-time"></span>';
      li.querySelector(".ev-label").textContent = info.label;
      li.querySelector(".ev-time").textContent = fmtTime(e.ts);
      return li;
    })
  );
}

function renderAll() {
  renderParcel();
  renderSecurity();
  renderDevice();
  renderEvents();
}

/* ---------------- commands ---------------- */
async function sendCommand(cmd) {
  const name = COMMANDS[cmd];
  const statusEl = $("cmdStatus");
  if (!isDeviceOnline()) toast("Box is offline — it will run when it reconnects");

  try {
    const id = await ds.sendCommand(cmd);
    clearTimeout(pendingCmd?.timer);
    statusEl.textContent = `Sending “${name}”…`;
    pendingCmd = {
      id,
      cmd,
      timer: setTimeout(() => {
        if (pendingCmd?.id === id) {
          statusEl.textContent = `“${name}” — no reply from the box yet`;
          pendingCmd = null;
        }
      }, 8000),
    };
  } catch (err) {
    console.error(err);
    statusEl.textContent = `Could not send “${name}”`;
    toast("Failed to send command");
  }
}

function handleAck(id) {
  if (!pendingCmd || pendingCmd.id !== id) return;
  clearTimeout(pendingCmd.timer);
  const name = COMMANDS[pendingCmd.cmd];
  $("cmdStatus").textContent = `✓ ${name} · ${fmtTime(Date.now())}`;
  toast(`${name} ✓`);
  if (navigator.vibrate) navigator.vibrate(30);
  pendingCmd = null;
}

/* ---------------- boot ---------------- */
async function main() {
  ds = await createDataSource({
    onStatus: (s) => {
      status = s;
      renderAll();
    },
    onEvents: (list) => {
      events = list;
      renderAll();
    },
    onAck: handleAck,
    onCommand: (c) => {
      if (c.cmd !== "T") return;
      lastPanic = c;
      renderAll();
    },
    onConnection: (c) => {
      cloudConnected = c;
      renderDevice();
    },
    onError: (msg) => toast(msg),
  });

  document.querySelectorAll("[data-cmd]").forEach((btn) =>
    btn.addEventListener("click", () => sendCommand(btn.dataset.cmd))
  );

  $("toggleEvents").addEventListener("click", () => {
    showAllEvents = !showAllEvents;
    renderEvents();
  });

  if (ds.mode === "mock") {
    $("simPanel").hidden = false;
    document.querySelectorAll("[data-sim]").forEach((btn) =>
      btn.addEventListener("click", () => {
        const result = ds.simulate[btn.dataset.sim]();
        if (btn.dataset.sim === "toggleDevice") {
          btn.textContent = result ? "Unplug device" : "Plug device back in";
        }
      })
    );
  }

  setInterval(() => {
    renderDevice();
    renderParcel();
    renderSecurity();
  }, 1000);

  renderAll();

  // Installable as a phone app (PWA). Needs https or localhost.
  if ("serviceWorker" in navigator) {
    navigator.serviceWorker.register("sw.js").catch(() => {});
  }
}

main();
