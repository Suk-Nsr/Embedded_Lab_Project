// Minimal service worker: makes the dashboard installable as a phone app.
// It does NOT cache anything — the dashboard always needs live data, and
// caching would serve stale files after every redeploy.
self.addEventListener("install", () => self.skipWaiting());
self.addEventListener("activate", (event) => event.waitUntil(self.clients.claim()));
self.addEventListener("fetch", () => {
  // Network only (default browser behaviour).
});
