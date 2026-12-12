# GlassKey

**Browser Audio Key, Camelot & BPM Analyzer for FL Studio (Windows VST3 & Standalone)**  
Created by **Rudra Balpande**

GlassKey lets you play any track, sample, or reference on **Chrome, Edge, Firefox, Brave, Opera, Vivaldi, or Arc** and detect its **musical Key, Camelot wheel code, BPM, tuning, chords, bass root, and scale notes** directly inside **FL Studio** — without routing virtual audio cables or letting FL Studio's own playback interfere.

![GlassKey Studio Mode](docs/images/studio-view.png)

![GlassKey Mini Bar](docs/images/mini-bar.png)

---

## Features

- **Automatic Browser Isolation (Windows 11 Process Loopback)** — requires Windows 11, or Windows 10 build 20348+; on older builds GlassKey says it has fallen back to system loopback (which includes your DAW audio)  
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
1. Download and extract **`GlassKey-v1.0.2-Windows-x64.zip`** from Releases.
2. Double-click **`Install_GlassKey.bat`** (approve the Windows prompt if `C:\Program Files\Common Files\VST3` requires Administrator access).
3. Open **FL Studio** → **Options** → **Manage plugins** → **Find installed plugins**.
4. Load **GlassKey** (`Fx | Analyzer`) on your **Master** or any Mixer insert.

### Option 2: Manual Install
- Copy `GlassKey.vst3` into `C:\Program Files\Common Files\VST3\GlassKey.vst3`.
- Optionally run `GlassKey.exe` directly as a Standalone desktop app.

### Which audio source is actually active?
The chip in the top-right of the Studio view names the live source:

| Chip text | Meaning |
| --- | --- |
| `Google Chrome (Isolated)` | Browser process tree only — the DAW is excluded |
| `Auto Browser` | Waiting for a browser to play something |
| `System Audio (Fallback)` / `includes DAW` | Process isolation was unavailable; **all** desktop audio (including FL Studio) is being analysed |
| `FL Studio Mixer` | The plugin's own channel input is being analysed |

The Settings tab shows the underlying reason (including the failing HRESULT) under
**Capture Source Mode**.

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

Or just run **`Build_Release.bat`**, which does exactly what the release workflow does — configure,
build, run the accuracy suite, and package `dist\GlassKey-v<version>-Windows-x64.zip` — and refuses to
package anything if a test fails.

### Build options
| Option | Default | Purpose |
| --- | --- | --- |
| `GLASSKEY_BUILD_PLUGIN` | `ON` | VST3 + Standalone targets |
| `GLASSKEY_BUILD_TESTS` | `ON` | `GlassKeyTests` DSP accuracy suite |
| `GLASSKEY_BUILD_PREVIEW` | `ON` | `GlassKeyPreview` UI screenshot tool |

The DSP test suite is platform independent and runs headless, which is how CI verifies every push:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DGLASSKEY_BUILD_PLUGIN=OFF -DGLASSKEY_BUILD_PREVIEW=OFF
cmake --build build --target GlassKeyTests
./build/GlassKeyTests_artefacts/Release/GlassKeyTests
```

JUCE is downloaded at configure time and pinned by SHA-256 (a checked-out `third_party/JUCE` is used
instead when present, which is how CI caches it). The version number lives in [`VERSION`](VERSION)
and is the single source of truth: the Windows `VERSIONINFO` resource is generated from it at
configure time, and `VERSION` must be `MAJOR.MINOR.PATCH` or configuration fails.

### Release
1. Bump [`VERSION`](VERSION) and add a `## x.y.z` section to [`CHANGELOG.md`](CHANGELOG.md).
2. Run `Build_Release.bat` locally (optional, but it is the same pipeline).
3. `git tag v1.0.1 && git push origin v1.0.1` — `.github/workflows/release.yml` verifies the tag
   matches `VERSION`, rebuilds, re-runs the accuracy suite, packages the VST3 + Standalone and
   publishes the GitHub release with that CHANGELOG section as its notes.

### Documentation
| Document | Contents |
| --- | --- |
| [`docs/DSP.md`](docs/DSP.md) | Architecture, thread model, thread-safety contract, and every tuning constant with its measured cost |
| [`docs/images/README.md`](docs/images/README.md) | What each screenshot shows and how to regenerate it with `GlassKeyPreview` |
| [`CONTRIBUTING.md`](CONTRIBUTING.md) | Build, test and PR expectations, including the bring-your-own-fixture rule |
| [`CHANGELOG.md`](CHANGELOG.md) | Every user-visible fix and change, newest first |
| [`SECURITY.md`](SECURITY.md) | How to report a vulnerability privately |
| [`installer/README.txt`](installer/README.txt) | What the installer does to your machine |

---

## Troubleshooting

**"Waiting for Browser" never changes.** Nothing with an audio session is playing, or the browser
is muted at the Windows mixer. Start playback, then click Detect. If you are on Windows 10 before
build 20348, process isolation is unavailable — see the chip table above.

**The key is wrong by a relative major/minor (e.g. reports A Major for an F# minor track).** The
detector leans on bass and phrase-start anchoring for that disambiguation, so material with a
walking or rootless bass, or a track that starts on a non-tonic chord, is genuinely ambiguous.
Play a section that resolves to the tonic and re-run Detect; the runner-up is always shown in the
right-hand column.

**BPM is exactly half/double.** Use the `/2` and `x2` buttons — the raw estimate is shown before
the multiplier so you can tell which one you are looking at.

**Nothing appears in FL Studio's plugin list.** Confirm `GlassKey.vst3` exists in
`C:\Program Files\Common Files\VST3`, then re-run *Options → Manage plugins → Find installed
plugins*. FL Studio ignores plugins installed while it is running.

**Detection runs slowly / results drift.** The analysis path costs roughly 1.5 % of real time on a
reference machine (see the performance note in [`docs/DSP.md`](docs/DSP.md)). If the Settings page
reports dropped samples, the analysis thread is not keeping up; close other heavy plugins or use a
shorter detection window.

**Nothing is detected while the tab is quiet.** GlassKey analyses quiet material on purpose — the
activity gate is relative to the recent level, with a −100 dBFS absolute floor, and the suite covers
0 to −70 dBFS. If a muted tab shows nothing, it is muted before the capture point (Windows mixer,
browser tab mute), not just turned down.

---

## Known limitations

- Browser isolation requires Windows 11 / Windows 10 build 20348+; older systems fall back to
  system loopback and will include DAW audio.
- Tempo detection is tuned for **58–188 BPM**; outside that range use `/2` or `x2`.
- The analyzer expects harmonic, tonal material. Solo drums, noise, speech and heavily distorted
  material produce low-confidence results by design (they are not silently "rounded" to a guess).
- Detection analyses a fixed 10/12/15 s window; there is no file-based analysis mode yet.
- Windows-only builds are produced; the DSP and tests build on macOS/Linux, the UI has not been
  validated there.

---

## License

Copyright (C) 2026 **Rudra Balpande**.

GlassKey is open-source software licensed under the **GNU Affero General Public License v3.0 (AGPLv3)** — see [LICENSE](LICENSE) and [NOTICE](NOTICE).  
Built with [JUCE 8](https://juce.com) (AGPLv3) and the Steinberg VST3 SDK (GPLv3).
