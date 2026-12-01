# ParcelGuard — Web Dashboard

Mobile web app for the ParcelGuard smart parcel box: the owner checks the box and controls the siren from their phone.
Plain HTML/CSS/JavaScript (ES modules), no build step.

- Parcel and security status tiles, plus an online/offline indicator driven by the 3-second heartbeat
- Red alert card "Tampering Detected" with a one-tap **Mute Siren**
- Remote controls: **Mute Siren** (`M`), **Panic Siren** (`T`), **Parcel Collected** (`R`), with delivery confirmation
- Activity log (latest 3, "See all" for 20)
- **Installable app (PWA)**: open the deployed URL on a phone → *Add to Home Screen*. It opens full-screen like a native app.
- **On a computer** (≥720 px wide) the app is shown inside a phone frame, which works well for projecting during the demo
- **Demo mode**: runs without hardware or cloud and adds a simulator panel (drop parcel, knock, unplug)

## Files

| File | Purpose |
| :--- | :--- |
| `index.html`, `style.css` | Layout and styling |
| `js/app.js` | UI logic and rendering |
| `js/dataSource.js` | The only file that talks to the cloud (Firebase or mock) |
| `js/config.js` | Firebase config. Leave `apiKey` empty to run in demo mode |
| `manifest.webmanifest`, `sw.js`, `icons/` | Makes it installable as a phone app (no offline caching on purpose) |
| `SCHEMA.md` | Data contract with the ESP32 bridge |

## Run locally

ES modules need a web server, so opening `index.html` directly will not work. Run:

```bash
cd Frontend
python -m http.server 8000
```

Then open http://localhost:8000. Add `?mock=1` to force demo mode even when Firebase is configured.

## Connect to Firebase

1. Firebase console → create a project → **Realtime Database** → create (test mode).
2. Project settings → *Your apps* → add a **Web app** → copy the config into `js/config.js`, including `databaseURL`.
3. The ESP32 must write data following `SCHEMA.md`.

## Deploy (Vercel)

1. Sign in to vercel.com with GitHub → **Add New → Project** → import `Embedded_Lab_Project`.
2. Set **Root Directory** to `Frontend`, Framework Preset to **Other**, and leave the build command empty.
3. Deploy. Every push to `main` redeploys automatically.

(GitHub Pages can only serve from the repo root or `/docs`, not from `/Frontend`, so Vercel is simpler here.)
