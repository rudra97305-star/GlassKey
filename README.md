# GlassKey

**Browser Audio Key, Camelot & BPM Analyzer for FL Studio (Windows VST3 & Standalone)**  
Created by **Rudra Balpande**

GlassKey lets you play any track, sample, or reference on **Chrome, Edge, Firefox, Brave, Opera, Vivaldi, or Arc** and detect its **musical Key, Camelot wheel code, BPM, tuning, chords, bass root, and scale notes** directly inside **FL Studio** — without routing virtual audio cables or letting FL Studio's own playback interfere.

![GlassKey Studio Mode](docs/images/studio-view.png)

![GlassKey Mini Bar](docs/images/mini-bar.png)

---

## Features

- **Automatic Browser Isolation (Windows 11 Process Loopback)**  
  Uses `VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK` and WASAPI active session detection to listen strictly to your browser process tree, excluding FL Studio's own instruments and drums. Includes one-click switching to **Specific App**, **System Loopback (All Desktop Audio)**, or **FL Studio Mixer Input** (0-latency pass-through).
- **Detect → Analyze (10–15s) → Locked Conclusion**  
  Click **Detect (12s)** while playing audio in your browser. GlassKey waits cleanly during silence, samples `10s / 12s / 15s` of active audio, and locks a weighted consensus **Conclusion** that won't jump around as chords change. (Optional **Continuous Live** mode is available in **Settings**.)
- **Studio-Grade Key & Tempo DSP**  
  - **Key & Tuning**: 8192-point FFT with parabolic peak interpolation, spectral-flatness percussive frame gating, automatic A4 tuning estimation (e.g., 440 Hz vs 432 Hz), separated `< 155 Hz` bass-root disambiguation (relative Major vs Minor), and EDMA + Temperley + Krumhansl-Kessler profile correlation.
  - **BPM**: 3-band logarithmic spectral flux (`30–180 Hz`, `180–2400 Hz`, `2400–9000 Hz`), adaptive local baseline thresholding, multi-harmonic comb autocorrelation, and beat-phase grid alignment with `/2`, `1x`, `x2`, and `TAP` tempo controls.
- **Producer Workflow Tools**  
  - **Camelot Wheel & Relative Key** (`11A` / `A Major 11B`), **Sharp/Flat** spelling toggle, **FL Studio Project Tempo** comparison (`FL: 128.0 MATCH`), **12-Note Live Chroma Spectrum**, **2-Octave Live Scale Piano Roll**, **Current Chord & Bass Note**, **Recent Detections History**, and collapsible **Mini Bar** mode.

---

## Installation (Windows 10/11 64-bit)

### Option 1: One-Click Installer (Recommended)
1. Download and extract **`GlassKey-v1.0.0-Windows-x64.zip`** from Releases.
2. Double-click **`Install_GlassKey.bat`** (approve the Windows prompt if `C:\Program Files\Common Files\VST3` requires Administrator access).
3. Open **FL Studio** → **Options** → **Manage plugins** → **Find installed plugins**.
4. Load **GlassKey** (`Fx | Analyzer`) on your **Master** or any Mixer insert.

### Option 2: Manual Install
- Copy `GlassKey.vst3` into `C:\Program Files\Common Files\VST3\GlassKey.vst3`.
- Optionally run `GlassKey.exe` directly as a Standalone desktop app.

---

## Building from Source

### Requirements
- Windows 10/11 (x64) with Windows SDK `10.0.20348+` (for `audioclientactivationparams.h`)
- Visual Studio 2022 / 2026 Build Tools (MSVC C++20)
- CMake 3.22+
- JUCE 8.0.6 (placed in `third_party/JUCE` or automatically downloaded via CMake `FetchContent`)

### Build & Run Tests
```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target GlassKey_VST3 GlassKey_Standalone GlassKeyTests
.\build\GlassKeyTests_artefacts\Release\GlassKeyTests.exe
```

---

## License

Copyright (C) 2026 **Rudra Balpande**.

GlassKey is open-source software licensed under the **GNU Affero General Public License v3.0 (AGPLv3)** — see [LICENSE](LICENSE) and [NOTICE](NOTICE).  
Built with [JUCE 8](https://juce.com) (AGPLv3) and the Steinberg VST3 SDK (GPLv3).
