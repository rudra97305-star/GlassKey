# Changelog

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
