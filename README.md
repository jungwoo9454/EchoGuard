**English** | [한국어](README.ko.md)

# EchoGuard — stop your speakers from leaking into your microphone

When you use Discord, Zoom, etc. with speakers instead of headphones, whatever comes out of the speakers (other people's voices, music, YouTube, games) gets picked up by your microphone. EchoGuard removes it with **acoustic echo cancellation** (a Kalman filter + WebRTC AEC3).
Unlike a noise gate, it removes the speaker sound **even while you are talking**, and keeps your voice.

```
Microphone ─────────────────────────────────┐
                                            ▼
Speaker output (loopback, all apps) ──► echo cancellation + noise suppression ──► CABLE Input ──► Discord/Zoom mic = "CABLE Output"
```

> The app's interface is currently in Korean. Menu names below are given as *English (Korean)*.

## 1. Install

### Installer (recommended)
Download `EchoGuard_Setup_<version>.exe` from [Releases](https://github.com/jungwoo9454/EchoGuard/releases) and run it → (admin prompt) → accept the license → Next.
- If VB-CABLE (the virtual microphone) is not installed, the **official VB-Audio installer** opens next → *Install Driver* → close it when done → **reboot**.
  (Skipped if it is already installed. VB-CABLE is donationware by VB-Audio Software: https://vb-cable.com)
- Options: start with Windows (in the tray), desktop shortcut.
- Settings and test recordings are stored in `%LOCALAPPDATA%\EchoGuard`. Uninstall from Windows Settings → Apps → EchoGuard (it asks whether to delete that folder too).
- The installer is not code-signed; if SmartScreen warns, choose *More info → Run anyway*.
- After installing, **if the Windows default output device has changed to "CABLE Input", switch it back to your speakers.** (EchoGuard detects this and tells you.)

### Building from source
1. Right-click `third_party\vbcable\VBCABLE_Driver_Pack45\VBCABLE_Setup_x64.exe` → **Run as administrator** → *Install Driver*
   (`make_installer.ps1` downloads the official package, checks its SHA-256 and extracts it. Original: https://vb-audio.com/Cable/)
2. Reboot, then check the default output device as above.
3. Build: see [Building](#building).

## 2. Usage

- Start EchoGuard from the Start menu (source build: `start.bat` or `build\EchoGuard.exe`). The window opens and processing starts immediately.
  - **Closing the window (X) keeps it running in the tray.** Click the tray icon to open the window; right-click → on/off, quit.
  - Only one instance runs; launching it again shows the existing window.
  - Tabs: **Status (상태)** — levels, before/after graph, echo statistics / **Settings (설정)** — devices, processing, advanced; *Apply* saves and reconnects / **Test (테스트)** / **About (정보)**
  - If Windows "Audio enhancements" are on for your speakers, a warning with an "Open sound settings" button appears at the top.
- Discord: Settings → Voice & Video → **Input device = CABLE Output (VB-Audio Virtual Cable)**
  - Turning off Discord's *Echo Cancellation* is recommended (avoids double processing). Noise suppression (Krisp) is up to you.
  - Output device: your real speakers (the default).
- Zoom: Audio → **Microphone = CABLE Output**

Start with Windows: Settings tab → **Start with Windows (in the tray)** (registers `EchoGuard.exe --tray` in the current user's Run key).

## 3. Updates

EchoGuard checks GitHub [Releases](https://github.com/jungwoo9454/EchoGuard/releases) for a new version (20 seconds after start, then once a day).
- When a new version is available, a banner appears at the top of the window (a tray notification if the window is hidden). **Update** → download → SHA-256 check → admin prompt → install → EchoGuard restarts automatically.
- The downloaded installer is run only if its SHA-256 matches the digest GitHub reports for the release asset. Settings and test recordings are kept.
- About tab → Updates: turn off automatic checks (`update_check=0`), check now, open the releases page.
- Versions older than 1.1.0 do not have this feature; install 1.1.0 or later manually once.

## 4. Before/after test

**Test** tab → Start (or console: `test.bat` = `build\EchoGuardCli.exe test`) — about 35 seconds:

| Phase | What to do | Measures |
|---|---|---|
| Q (3 s) | Stay quiet | Background noise |
| A (12 s) | Don't talk; a test sound plays | **Speaker sound removed (dB)** |
| B (8 s) | Talk; speakers silent | **Voice preserved (dB)** |
| C (12 s) | Talk while the test sound plays | Double talk — listen to check |

Results: `test_results\<date>\` (installed: `%LOCALAPPDATA%\EchoGuard\test_results`, source build: project folder)
- `0_before_then_after.wav` — the whole raw recording → 1 s silence → the whole processed recording (for quick listening)
- `1_before_mic_raw.wav`, `2_after_processed.wav`, `3_speaker_reference.wav`, `report.txt`
- Results stay until you delete them (about 20 MB each). Check sizes and delete them under "Saved test data" in the Test tab
  (the latest result is kept unless you enable "also delete the latest result"; only the date/selftest folders EchoGuard created are deleted).

Options: `test.bat --play myfile.wav` (use a 48 kHz WAV as the test sound), `test.bat --no-play` (play YouTube etc. yourself; pause it during phase B).

Other commands:
- `EchoGuardCli.exe list` — device names + speaker audio-enhancement status
- `EchoGuardCli.exe run` — run in the console instead of the GUI (status line)
- `EchoGuardCli.exe selftest` — verify the AEC with synthetic signals, no devices needed
- `EchoGuardCli.exe offline mic.wav ref.wav out.wav` — reprocess a test recording with other settings (e.g. `--aec_strength=max --noise_suppression=high`)

## 5. Settings (Settings tab, or edit `EchoGuard.ini` and restart)

Values changed in the GUI are saved to `EchoGuard.ini`; comments and advanced entries (`aec3.*` etc.) are preserved.
`EchoGuard.ini` location: next to the exe if one exists there (portable), the project folder for source builds (`build\`), otherwise (installed) `%LOCALAPPDATA%\EchoGuard`.

| Key | Default | Description |
|---|---|---|
| `mic` | (empty) | Part of the microphone name. Empty = Windows default microphone (if that is CABLE Output, the first real microphone) |
| `ref` | (empty) | Your real speakers. Empty = follow the Windows default output (reconnects automatically when it changes) |
| `out` | `CABLE Input` | Virtual cable |
| `aec_strength` | `normal` | `strong`/`max` suppress residual echo more while you talk (may thin your voice slightly) |
| `noise_suppression` | `moderate` | `off/low/moderate/high/veryhigh` |
| `mic_gain_db`, `out_gain_db` | 0 | Gain |
| `ref_advance_ms` | 0 | Only when the test report recommends it |
| `kalman` | 1 | Remove linear echo with a Kalman filter (PBFDKF) before AEC3 → the suppressor cuts less, so your voice survives double talk better |
| `kalman_ms` | 200 | Kalman filter length (ms). Must cover the echo delay + room reverberation |
| `kalman_track` | 0.999 | Smaller = follows a changing echo path faster (too small = unstable) |
| `kalman_noise` | 1 | Larger = the filter wobbles less during double talk; smaller = adapts faster |
| `out_exclusive` | 1 | Open the virtual cable in exclusive mode. In shared mode, screen-share/app audio capture (Discord etc.) also picks up the mic audio EchoGuard sends, so it ends up in your stream |
| `update_check` | 1 | Check GitHub for new versions (also toggled in the About tab) |
| `stereo_ref` | 0 | 1 = model left/right speaker echo separately (made results worse in our tests, so off by default) |
| `aec3.<name>` | — | Tune AEC3 internals directly (advanced). E.g. `aec3.ep_len=0.5`, `aec3.ep_nearend_len=0.3`. See `ApplyOverride` in `src/aec.cpp` |

## 6. How it works

### Processing pipeline

```
                      ┌──────────────── engine thread ("Pro Audio" priority) ────────────────┐
 Microphone ─WASAPI capture (RAW, event)─► mic FIFO ───────┐
                                                           ├─► 10 ms frames ─► ① Kalman filter ─► ② WebRTC AEC3 ─► ③ noise suppression ─┐
 Speakers ──WASAPI loopback──────────────► reference timeline ┘     (aligned by        (linear echo)      (residual echo +       high-pass, (AGC)   │
                                           (QPC timestamps)         timestamp)                             nonlinear suppressor)                    │
                                                                                                                                                    ▼
 Discord/Zoom ◄── "CABLE Output" ◄── VB-CABLE ◄── CABLE Input (exclusive mode) ◄── output stage (±0.2 % drift resampler) ◄──────────────────────────┘
```

1. **Capture** (`src/audio.cpp`)
   - The microphone is opened with WASAPI in *RAW* mode, so Windows voice effects don't process it twice.
   - The **reference** — everything that comes out of the speakers, from every app — is captured with WASAPI *loopback* on the speaker device. That reference is what the echo cancellers subtract.
2. **Time alignment**
   - Every packet from both devices carries a QPC (high-resolution clock) timestamp. Samples are placed on a shared 48 kHz timeline, so each 10 ms mic frame is paired with the speaker audio that was playing at the same moment.
   - Processing waits `ref_wait_ms` (20 ms) for the loopback data to arrive. Gaps in the loopback are treated as silence.
   - The remaining acoustic delay (speaker → air → mic) is estimated by AEC3.
3. **① Kalman filter — linear echo** (`src/kalman.cpp`)
   - A partitioned-block frequency-domain Kalman filter (PBFDKF; Enzner & Vary 2006, Kuech et al. 2014), 200 ms long. It models the echo path (speaker → room → mic) and subtracts the predicted echo.
   - It treats the echo path as a slowly changing state, so it keeps up when you move. It also slows its own adaptation automatically while you talk (double talk), so your voice doesn't confuse it.
   - Removing most of the echo *linearly* here means the later suppressor has less to cut, and your voice is preserved during double talk.
4. **② WebRTC AEC3 — residual echo** (`src/aec.cpp`)
   - AEC3 from WebRTC AudioProcessing removes what is left: more linear echo, then a nonlinear suppressor for anything that can't be subtracted.
   - It is tuned for voice: in `normal`, the residual-echo reverb tail is assumed shorter (0.83 → 0.5, 0.3 while you talk). Measured on test recordings, this keeps much more of your voice's high frequencies during double talk.
5. **③ Noise suppression**: WebRTC noise suppression, high-pass filter and optional AGC, in the same AudioProcessing module.
6. **Output**
   - The microphone and the virtual cable run on different clocks. The output stage absorbs that drift with a tiny variable resampler (±0.2 %, 4-point Hermite), instead of periodically dropping or padding 10 ms.
   - The result is written to **CABLE Input in exclusive mode**. Shared-mode playback passes through the Windows audio engine, so other apps' *process loopback* capture (Discord/OBS screen-share audio = "every app except me") would pick up your processed mic. Exclusive mode bypasses the engine. If exclusive mode isn't possible, EchoGuard falls back to shared mode and shows a warning.
   - VB-CABLE delivers the audio to **CABLE Output**, which Discord/Zoom use as the microphone.

Added latency on the mic path is about 30–50 ms.

### Program structure

| Thread | Role |
|---|---|
| GUI thread | Dear ImGui + Direct3D 11 window, tray icon, timers. Draws ~30 fps while visible, nothing while hidden |
| Engine host | Starts the engine and restarts it automatically when a device is unplugged, the default output changes or an error occurs |
| Engine | The real-time pipeline above, on a "Pro Audio" MMCSS thread. Publishes levels/statistics through lock-free atomics (`Meter`) |
| Updater / test | GitHub release check and download, and the before/after test, each on its own thread |

| Source | Contents |
|---|---|
| `src/audio.cpp` | WASAPI capture/loopback/output, QPC timestamp alignment, drift resampler, exclusive-mode output, device and audio-enhancement queries |
| `src/kalman.cpp` | Kalman (PBFDKF) linear echo canceller |
| `src/aec.cpp` | WebRTC AudioProcessing wrapper (AEC3 tuning, noise suppression) |
| `src/core.cpp` | Settings (`EchoGuard.ini`), engine host (auto-reconnect), test, offline processing |
| `src/gui.cpp` | GUI and tray |
| `src/update.cpp` | GitHub release check, download, SHA-256 verification, installer launch |
| `src/cli.cpp` | Console commands (`EchoGuardCli.exe`) |
| `src/wav.cpp` | WAV I/O, test signals |
| `installer/EchoGuard.iss` | Inno Setup installer (EchoGuard + VB-CABLE) |

## Notes

- Double talk and voice quality: see the AEC3 tuning above. If a little echo remains, `aec3.ep_len=0.83` restores the original value.
- If the speakers are **so loud they distort**, a little echo may remain → lower the volume slightly or use `aec_strength=strong`.
- The reference is "everything going to the speaker device". Discord's output must go to the same speakers.
- **Screen-share audio**: in exclusive mode the Windows volume slider for CABLE Input does not apply; adjust the level with `out_gain_db`. If another program is using CABLE Input, or exclusive mode is disabled in its device properties, EchoGuard runs in shared mode and shows a warning.

## Building

`pwsh -File build.ps1`
- On first run it builds WebRTC AudioProcessing v2.1 (freedesktop) statically with MSVC. It also downloads Dear ImGui v1.93.1 and the Pretendard font v1.3.9 (SIL OFL); the font's SHA-256 is checked and it is embedded in the exe.
- Output: `build\EchoGuard.exe` (GUI, tray) and `build\EchoGuardCli.exe` (console commands).
- If EchoGuard is running from `build\`, quit it from the tray before building.
- Requires: Visual Studio C++ tools, git, Python (meson is installed automatically), ninja.

Installer: `pwsh -File make_installer.ps1` → `dist\EchoGuard_Setup_<version>.exe`
- Steps: download the official VB-CABLE package and check its SHA-256 → `build.ps1` → Inno Setup 6.
- Install Inno Setup with `winget install JRSoftware.InnoSetup`.
- The version is in `src/version.h`; the installer script is `installer/EchoGuard.iss`.

Releasing a new version (delivered through auto-update): bump the version in `src/version.h` and commit → `pwsh -File release.ps1 -Notes "what changed"`
- Steps: build the installer → `git push` → upload it to GitHub release `v<version>` → check that GitHub's SHA-256 matches the local file.
- The `gh` CLI must be logged in.
- The asset must be named exactly `EchoGuard_Setup_<version>.exe` for the app to find it.

## License

EchoGuard is MIT-licensed (`LICENSE`). Copyright and license texts for the open-source components in the executable are in `THIRD_PARTY_NOTICES.txt`, which is copied to `build\` when building. Ship both files with the exe. The components are:
- WebRTC AudioProcessing, Abseil, PFFFT, RNNoise — BSD/Apache 2.0
- Dear ImGui — MIT
- Pretendard font — SIL OFL 1.1

VB-CABLE is not part of EchoGuard. It is donationware by VB-Audio Software under its own license (https://vb-audio.com/Services/licensing.htm).
- The installer contains the official VB-Audio driver package **unmodified**, and runs VB-Audio's own installer only when VB-CABLE is missing (with attribution).
- Business/commercial use requires a license from VB-Audio.
