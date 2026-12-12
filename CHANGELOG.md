# Changelog

## Unreleased

_Nothing yet._

## 1.1.0

### Fixed
- **A host block larger than the prepared size silently disabled analysis.** In FL Studio Mixer
  Input mode the mix-down required the whole block to fit the scratch buffer, so a host that sends a
  bigger block than `prepareToPlay()` announced had every sample dropped. The mix-down now runs in
  scratch-sized chunks, so any block size is analysed without allocating on the audio thread.
- **A looping chord progression was reported as a new track every few seconds.** Continuous mode
  compared the current chord's chroma against the accumulated chroma and, when the cosine similarity
  dropped below 0.42, treated it as a track switch: both detectors were decayed by ~75 %, the
  generation id was bumped, `activeSeconds` reset and a history row was written. Any 4-chord loop
  does that, because the accumulated chroma contains the whole loop. The rule is now "the classified
  key changed and stayed changed for 4 s with ≥ 55 % confidence", which leaves a loop untouched
  (92 BPM fixture: 55.2 % → 99.0 % confidence, no history spam) and still fires on a real key change.
- **Quiet sources were never analysed.** Two absolute thresholds made detection level-dependent: the
  activity gate demanded 0.0012 RMS (−58 dBFS), and `BpmDetector::computeTempogram()` bailed out when
  the onset envelope's RMS fell below 0.015. A browser tab, game or master at −40 dBFS therefore
  either produced a wrong BPM (131 instead of 128) or nothing at all. The gate is now relative to a
  2.5 s peak-follower with a −100 dBFS absolute floor, and the tempogram only rejects degenerate
  energy. Detection is level-invariant from 0 to −70 dBFS (new fixture).
- **BPM analysis was 7.6 % of real time**, enough to starve the analysis thread on a loaded machine.
  The integer-lag autocorrelation is memoised per window, lag energy comes from prefix sums, the
  beat-phase histogram accumulates incrementally instead of calling `std::fmod` per sample, and
  octave siblings no longer count as rivals. Same results, **1.3 % of real time**.
- **Crash risk: analysis state was reset from the message thread.** `resetAnalysis()` cleared
  `KeyDetector`/`BpmDetector` (both `std::deque`-backed) while the analysis thread was reading
  them, so hitting **Reset** mid-analysis, or switching analysis mode, could invalidate a deque
  under `computeTempogram()`. All DSP reset work now happens on the analysis thread; the public
  API only raises a flag.
- **Key accuracy: relative major/minor was resolved with a global `+0.05` minor bonus.** Replaced
  with an antisymmetric tie-break driven by bass and phrase-start anchoring. All five key fixtures
  now resolve correctly at 99 % confidence (F# minor was 69 % before, and flipped to the relative
  A major once the constant was removed).
- **Process-loopback completion event could be closed while the COM callback was still pending**,
  signalling a recycled handle. The handler now owns its event.
- **Unsupported capture formats produced digital silence** (8-bit, 64-bit, encoded/bitstream
  endpoints) instead of an error. These are now rejected with `AUDCLNT_E_UNSUPPORTED_FORMAT`.
- **Silent sample drops.** `push()` failures were ignored, so a stalled analysis thread produced a
  discontinuous audio stream with no warning. Drops are now counted and surfaced in Settings.
- Autocorrelation skipped fractional-lag interpolation for roughly half of all candidate lags.
- A config change could be dropped when a capture rebuild was throttled.
- `alternateBpm` ignored the `/2`, `1x`, `x2` multiplier; the FL Studio tempo comparison compared
  rounded integers instead of the real tempi.

### Changed
- Editor window is now actually resizable (`setResizable` was never called, so the resize limits
  were dead code).
- Switching Studio ↔ Settings no longer resets the window size.
- The Lock button only locks. It used to relaunch the Copy action in windowed mode, duplicating a
  different control.
- Source chip now warns when capture has fallen back to system loopback (`includes DAW`).
- Audio enumeration backs off from 2 Hz to 0.5 Hz while a session is live; history and source
  label refresh at 2 Hz instead of 30 Hz.
- Version is read from `VERSION` (single source of truth); JUCE download is hash-pinned.
- The Windows `VERSIONINFO` resource is now generated from `VERSION` by CMake
  (`Source/Resources/GlassKeyVersion.rc.in`), so `FILEVERSION`/`PRODUCTVERSION` can no longer drift
  from the shipped version. `VERSION` must be `MAJOR.MINOR.PATCH` or configuration fails.

### Added
- Tests: 10-chord naming fixture (triads, sevenths, sus, power, dim), a level-invariance fixture that
  runs the 128 BPM bed at 0 / −20 / −40 / −55 / −70 dBFS, and a track-change fixture asserting that
  a looping progression is stable while a real key change still fires.
- `Build_Release.bat` — one command for configure → build → test → zip, refusing to package if the
  accuracy suite fails. Its artefact name (`GlassKey-v<version>-Windows-x64.zip`) matches the one
  the release workflow publishes and the README tells users to download.
- `.github/workflows/release.yml` — a `v*` tag verifies against `VERSION`, rebuilds, re-runs the
  suite, packages the VST3 + Standalone and publishes the GitHub release with the matching
  CHANGELOG section as its notes. `.github/dependabot.yml` keeps the workflow actions current.
- CI caches JUCE 8.0.6 (immutable tarball, SHA-256 verified) and cancels superseded runs.
- CI runs the accuracy suite under AddressSanitizer + UndefinedBehaviourSanitizer and under
  ThreadSanitizer, with JUCE instrumented too (an uninstrumented `juce_core` makes TSan report false
  data races on every ring-buffer copy). The threaded fixture now waits up to 40 s so sanitizer
  builds do not trip on their own slowdown.
- `docs/images/README.md` documents what each screenshot shows and how to regenerate it.
- README gains a documentation index and release instructions.
- CI: headless DSP test job plus a Windows plugin build, with a version-consistency check.
- Build options `GLASSKEY_BUILD_PLUGIN`, `GLASSKEY_BUILD_TESTS`, `GLASSKEY_BUILD_PREVIEW`.
- Tests for the Camelot wheel, enharmonic spelling, scale masks, the ring buffer, negative
  controls (silence/white noise) and the threaded analyzer path including a reset stress case.
  The suite now runs on any OS (the WASAPI smoke test is Windows-only).
- `docs/DSP.md` (architecture, thread model, constant tables), `CONTRIBUTING.md`, `SECURITY.md`.

## v1.0.0 — 2026-12-02
Initial public release by **Rudra Balpande**.

### Highlights
- **Browser-Isolated Windows Capture**: Uses Windows 11 Process Loopback (`VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK`) and WASAPI session detection to isolate audio from Chrome, Edge, Firefox, Brave, Opera, Vivaldi, and Arc so DAW playback does not interfere.
- **Detect & Conclusion Workflow**: Click **Detect (12s)** (configurable 10s / 12s / 15s, or Continuous Live mode) to analyze active audio and lock a consensus Key, Camelot code, BPM, and tuning conclusion.
- **High-Accuracy DSP**:
  - 8192-point FFT chromagram with parabolic peak interpolation, spectral-flatness percussive gating, dynamic A4 tuning calibration (e.g., 440 Hz / 432 Hz), separated sub-155 Hz bass-root disambiguation, and EDMA + Temperley + Krumhansl-Kessler key classification.
  - Multi-band logarithmic spectral flux onset detection (`30–180 Hz`, `180–2400 Hz`, `2400–9000 Hz`) with multi-harmonic comb autocorrelation and beat-phase grid refinement.
- **Producer Studio UI & Mini Bar**:
  - Matte forest-charcoal & sage aesthetic with editorial serif typography, beat-reactive orbital Camelot radar, live chord & bass monitor, 2-octave live scale piano roll, split chroma spectrum visualizer, FL Studio project tempo comparison, tap tempo, `/2` / `1x` / `x2` multipliers, and clickable detection history.
- **Windows Distribution**: Includes VST3 plugin, Standalone `.exe`, and 1-click Windows installer/uninstaller scripts.
