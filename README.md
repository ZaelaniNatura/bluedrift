# Blue Drift (M1 + M3 build)

A calm, native Android swim-around game. No Unity, no WebView: Kotlin for the app shell + a small C++17 / OpenGL ES 3.0 engine.
This first build contains **Milestone 1** (app, renderer, controls, debug overlay) and **Milestone 3** (the water look + post pass),
drawn over a placeholder seabed (real streamed terrain arrives in M2).

You do NOT need Android Studio or a PC. Everything is built by GitHub for free.

---

## 1. Put the files on GitHub (phone browser is fine)

1. Sign in at github.com. Tap **+** -> **New repository**. Name it `bluedrift`, keep it **Public**, tap **Create repository**.
2. Unzip `BlueDrift.zip` with your phone's Files app. You get a flat list of files (no folders to worry about).
3. In your new repo tap **Add file** -> **Upload files**. Select ALL the unzipped files at once
   (`.cpp`, `.h`, `.kt`, `.gradle`, `.xml`, `.txt`, `.sh`, `.yml`, `.properties`, `README.md`).
   Wait until every file shows as uploaded, then tap **Commit changes**.
4. Create the workflow file (GitHub needs it inside a hidden folder, so do this by hand):
   - **Add file** -> **Create new file**
   - In the name box type exactly: `.github/workflows/build.yml` (typing the slashes creates the folders)
   - Open the uploaded `build.yml` in the repo, copy everything, paste it into the new file, tap **Commit changes**.
   - You can delete the root `build.yml` afterwards; it is only a copy.

## 2. Build the APK

1. Open the **Actions** tab. A run called **Build APK** starts by itself after your commit (about 6-12 minutes the first time).
   If nothing is running: Actions -> **Build APK** -> **Run workflow**.
2. Wait for a green check mark. Open the run, scroll to **Artifacts**, tap **BlueDrift-debug-apk** to download a zip.
3. Unzip it. Inside is `app-debug.apk`.

## 3. Install on the phone

1. Tap `app-debug.apk`. If Android asks, allow **Install unknown apps** for your Files app or browser.
2. Install, open **Blue Drift**. The APK is debug-signed, no keystore needed.

## 4. Controls

- Left half of the screen: touch and drag = floating joystick (swim where you look).
- Right half: drag = look around.
- Two round buttons at the bottom right: swim up / swim down.
- Top-right buttons: **DBG** show/hide the debug panel, **30 FPS / 60 FPS**, **RES** (render scale 60/75/90/100 %),
  **TIME** (day/night: off, slow, fast), **COPY** and **SHARE** (send me the log).

## 5. When something fails

**Build failed (red X in Actions):**
1. Open the failed run -> under **Artifacts** download **build-log** (a text file), or open the red step and copy the last ~60 lines.
2. Paste it to me.

**App crashes, shows a red screen, or looks wrong:**
1. Reopen the app, tap **COPY** (top-right), paste into a message to me. The log includes shader compile errors,
   GL version, device name and the log from the previous run (so it still works after a crash).
2. A **red screen** means the renderer failed to start (safe mode); the debug panel tells why.

## 6. What to check and tell me (M1 + M3)

- Does it install and open? Does the debug panel show FPS near 30 with `swap` and `cpu` times?
- Does the water look turquoise near the surface and blue-dark when you dive? Do red things lose colour with depth?
- Caustics (moving light net) on the sand when shallow? Rays/glow around the sun when looking up?
- Swim up near the surface and look up: a bright circle (Snell's window) with darker mirror-like water outside it?
- Any flicker, banding, stutter? Which RES setting keeps 30 FPS steady? Try 60 FPS too and note temperature after 10 minutes.

## Notes

- 45 FPS is not offered: a 60 Hz screen cannot pace 45 evenly, so it would judder. 30 or 60 only.
- Placeholder content in this build: camera-snapped seabed grid and 140 boulders around the start point. M2 replaces them with streamed chunks.
- Files in this zip are flat on purpose; `arrange.sh` (run by the workflow) moves them into the Android folder layout.
