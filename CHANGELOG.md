# Changelog

## Unreleased

### Fixed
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

### Added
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
