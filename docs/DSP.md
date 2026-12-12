# GlassKey — architecture and DSP notes

This document explains how audio gets from the browser into a key/BPM conclusion, which
threads own which state, and what every tuning constant means. Read it before changing
anything in `Source/DSP/`.

---

## 1. Pipeline

```
 browser / app audio
        │  WASAPI loopback (process-tree or device)
        ▼
 WindowsLoopbackCapture ::captureThreadMain()      ← "capture thread"
        │  downmix to mono, push()
        ▼
 MonoAudioRingBuffer   (lock-free SPSC, 1 << 18 samples ≈ 5.4 s @ 48 kHz)
        │  pop()
        ▼
 AudioAnalyzer ::run()                             ← "analysis thread"
        │  optional decimation to ≈48 kHz, then 512-sample hops
        ├─► BpmDetector    (2048-pt FFT → 3-band log flux → tempogram)
        ├─► KeyDetector    (8192-pt FFT → chroma → profile correlation)
        ▼
 AnalysisSnapshot (mutex-protected, copied by the UI)
        │
        ▼
 GlassKeyAudioProcessorEditor ::timerCallback()    ← message thread, 30 Hz
```

Two extra entry points exist:

* **DAW mixer input** (`AudioSourceMode::PluginMixerInput`): `processBlock()` downmixes the
  host buffer and pushes it into the same ring buffer. The capture thread idles.
* **Offline mode**: `prepareOffline()` / `processOfflineBlock()` bypass the ring buffer and the
  thread entirely. This is what `Tests/DspAccuracyTests.cpp` uses.

---

## 2. Thread model (read this before touching reset logic)

| State | Owner |
| --- | --- |
| `MonoAudioRingBuffer` | SPSC: capture thread / audio thread writes, analysis thread reads |
| `KeyDetector`, `BpmDetector`, `slidingWindow`, hop counters, session votes | **analysis thread only** |
| `AnalysisSnapshot`, `historyEntries` | shared, guarded by `AudioAnalyzer::stateMutex` |
| `tapTimestampsMs`, `tapBpmValue` | shared, guarded by `tapMutex` |
| `sourceSampleRate`, `decimation*` | analysis thread (set from the ring buffer's atomic sample rate) |
| atomics (`pendingReset`, `pendingStartDetect`, `lockedFlag`, …) | any thread |

The rule that matters: **`KeyDetector` and `BpmDetector` are `std::deque`/`std::array` based and
must never be mutated from another thread.** They used to be reset directly from
`resetAnalysis()`, which the editor calls from the message thread — that raced with
`BpmDetector::computeTempogram()` indexing `odfBuffer` and could invalidate a deque's storage
mid-read.

The current contract:

* `resetAnalysis()` / `startDetection()` from the message thread only raise an atomic flag and
  return.
* `AudioAnalyzer::run()` performs the actual work at a safe point: `pendingReset` →
  `drainRingBuffer()` + `resetToIdleState()`, `pendingStartDetect` → `drainRingBuffer()` +
  `beginDetectionReset()`.
* When the thread is not running (offline tests), the same helpers run inline.

### Verifying the thread model

CI runs the suite twice under sanitizers (`sanitizers` job): AddressSanitizer with
UndefinedBehaviourSanitizer, and ThreadSanitizer. Two things are worth knowing before you debug a
report:

* **JUCE must be instrumented too.** The ring buffer's ordering lives inside `juce::AbstractFifo`
  (`validStart`/`validEnd`, seq_cst). If `juce_core` is compiled without `-fsanitize=thread`, TSan
  cannot see those atomics and reports a "data race" on every payload `memcpy` at the wrap boundary
  — with zero data corruption. Passing the sanitizer through `CMAKE_CXX_FLAGS` (as the CI job does)
  makes it clean.
* **The threaded fixture needs a long budget.** TSan slows the analysis thread by roughly an order
  of magnitude, so the `Threaded analyzer` check waits up to 40 s for `Concluded`; a healthy build
  leaves the loop in about a second.

If a sanitizer build reports a race *inside* GlassKey's own state, it is real: the fix is always to
move the write to the owning thread and signal with an atomic, never to widen a lock.

If you add state that the analysis thread reads, put it behind the same flag or keep it constant
for the life of a detection window.

---

## 3. Key detection

`KeyDetector` accumulates a 12-bin chroma from an 8192-point Hann-windowed FFT (5.86 Hz per bin at
48 kHz), hop 2048 samples (23.4 Hz).

Per frame:

1. **Tuning estimate** — parabolic interpolation on spectral peaks between 110 Hz and 1.2 kHz,
   bucketed into a 100-bin (±50 cent) histogram that decays by 0.985 per frame. The mode of the
   histogram becomes `currentTuningHz` (so 432 Hz material is analysed against A4 = 432 Hz, and
   the UI can show the deviation).
2. **Percussive gating** — spectral flatness over 200–3600 Hz; low flatness (tonal) → gate ≈ 1,
   high flatness (drums/noise) → gate ≈ 0.02. Guarded frames still contribute lightly.
3. **Chroma** — peaks only below 240 Hz (bass needs the resolution), peaks + a 0.16-weighted
   continuum above. Gaussian weighting around the nearest semitone (σ = 0.16 semitone) rejects
   notes more than 0.36 semitone off the grid.
4. **Bass split** — energy below 155 Hz feeds a separate bass chroma, attenuated 4× below 54 Hz to
   keep kick drums out of the tonic estimate.
5. **Smoothing** — short-term (0.80/frame ≈ 0.21 s) drives the live chord readout; long-term
   (0.992/frame ≈ 5.3 s time constant, ≈16 s to 5 %) accumulates the window used for the key.

Classification (`classifyKey()`) correlates the normalised, mean-removed chroma against blended
EDMA (0.60) + Temperley (0.25) + Krumhansl–Kessler (0.15) profiles for all 24 keys, adds the bass
bonuses, and smooths the 24 scores with an EMA before ranking.

### Track-change detection

Continuous mode reports a new track when the **classified key** changes and stays changed for
`kTrackChangeHoldSeconds` (4 s) with at least `kTrackChangeMinConfidence` (55 %) behind it. On a
report the analyzer decays both detectors (`decayForTrackChange()`), bumps the generation id and
writes a history row.

The previous rule compared the current chord's chroma with the accumulated chroma and fired when
their cosine similarity fell below 0.42. That is not a track-change test: a 4-chord loop is
accumulated as one blended chroma that no single chord matches, so every loop of a progression was
reported as a new track — decaying confidence to ~55 %, resetting `activeSeconds` and pushing
spurious history rows. On a looping 128 BPM bed at 92 BPM this repeated every 5.2 s; the same
fixture now holds 99 % confidence with zero history rows, and a genuine key change is still
detected (the `Track-change detection` check covers both directions).

### Tuning constants (`Source/DSP/KeyDetector.cpp`)

| Constant | Value | Meaning |
| --- | --- | --- |
| `kBassTonicBonus` | 0.34 | candidate's pitch class carries the accumulated bass energy |
| `kBassFifthBonus` | 0.04 | candidate's fifth is in the bass |
| `kPhraseAnchorBonus` | 0.24 | matches the bass anchor captured during the first ~1 s |
| `kBassEvidenceWeight` | 0.35 | weight of accumulated bass in the relative-pair tie-break |
| `kAnchorEvidenceWeight` | 0.65 | weight of the phrase-start anchor in the same tie-break |
| `kRelativePairBonus` | 0.25 | strength of the antisymmetric relative-pair tie-break |
| `kQuickAdaptAlpha` / `kSteadyAdaptAlpha` | 0.30 / 0.14 | score EMA while warming up / afterwards |
| `kQuickAdaptFrames` | 45 | ≈1.9 s of warm-up at the 23.4 Hz hop rate |
| `kScoreFloor` / `kScoreSpan` | 0.15 / 0.72 | score → 0–100 % confidence mapping |
| `kMarginSpan` | 0.22 | leader/runner-up margin → 0–100 % margin quality |
| `kBaseQualityWeight` / `kMarginQualityWeight` | 0.60 / 0.40 | mix of the two confidence terms |
| `kMinFramesForValid` / `kMinScoreForValid` | 8 / 0.18 | validity gate |

**Relative major vs minor.** A relative pair (F# minor / A major) shares 6 of 7 scale degrees, so
profile correlation cannot separate them. Each candidate is therefore compared against its
relative partner with `tonicEvidence()`, and the bonus goes to whichever of the two owns the bass
and phrase-start anchor. The term is antisymmetric and depends only on the candidate index, so it
is stable frame to frame.

> History: this used to be an unconditional `+0.05` on every minor candidate. That biased every
> conclusion towards the relative minor, inflated the reported confidence margin, and silently
> propped up the F# minor test fixture (which flipped to A major the moment the constant was
> removed). Do not reintroduce a global constant here — fix the evidence weighting instead.

---

## 4. BPM detection

`BpmDetector` runs a 2048-point FFT every 512 samples (93.75 Hz ODF rate) and computes
positive-only log-spectral flux in three bands: 30–180 Hz (×1.65), 180–2400 Hz (×1.0),
2400–9000 Hz (×0.40).

* A 36-frame (~0.38 s) local mean is subtracted to make onsets adaptive to level.
* The ODF history keeps up to 1600 frames (≈17 s).
* Every 12 hops (≈128 ms) `computeTempogram()` sweeps 58–188 BPM in 0.25 BPM steps, scoring each
  candidate with a 4-harmonic lag autocorrelation (weights 1.00 / 0.52 / 0.26 / 0.14), a 32-bin
  beat-phase grid sharpness term, and a small prior centred on 120 BPM.
* Half/double-time guards penalise candidates whose T/2 lag is as periodic as T.
* The winner is refined with parabolic interpolation on the candidate axis, filtered through a
  14-estimate cluster mode, and smoothed (0.72/0.28) with a 4 BPM jump threshold.

### Performance note

`computeTempogram()` used to be the project's hotspot: every candidate lag recomputed its own dot
product, so one estimate cost O(candidates × ODF length) ≈ 5 M inner iterations, roughly 8×/s while
a detection window is open. It now costs **1.3 % of real time** for a 20 s stereo bed (measured
with a synthetic 128 BPM kick/hat/chord fixture; it was 7.6 % before), via four changes that leave
the scoring identical:

* The integer-lag autocorrelation is memoised per window. Candidates at 0.25 BPM resolution share
  integer lags heavily, so the number of distinct dot products drops from ~2000 to a few hundred.
  An empty cache slot is marked with `-1.0`; every cached term is non-negative, so the sentinel is
  unreachable.
* Lag energy comes from a prefix-sum table, making the normalisation O(1) per lag instead of a
  second scan.
* The beat-phase histogram accumulates incrementally instead of taking `std::fmod` per sample.
* Octave siblings (candidate ratio ≈ 2.0 or 0.5) no longer count as rivals, so a correct octave
  decision no longer drags confidence down by ~45 points.

If you need it cheaper still, the safe direction is a single FFT-based autocorrelation per window,
or decimating the ODF to a fixed 50–100 Hz grid *and re-tuning the phase-grid resolution*. Do not
just drop the harmonic orders — octave disambiguation depends on them.

### Level independence

No part of the BPM path may gate on absolute level. Every score is a ratio (normalised
autocorrelation, phase-histogram contrast, harmonic balance), so the onset envelope's energy is only
checked for being degenerate or non-finite. An absolute gate here silently disabled BPM detection
for quietly attenuated sources; the suite covers 0 to −70 dBFS and must keep passing.

---

## 5. Detection workflow

`AnalysisMode::WindowedConclusion` (default):

1. `Ready` — nothing is collected; key/BPM in the snapshot are never overwritten.
2. User clicks **Detect** → `WaitingForAudio` (the ring buffer is drained first).
3. The first *active* hop → `Detecting`; `activeSeconds` accumulates and per-frame votes are
   recorded. Activity is judged relatively: a hop is active when its RMS is above a −100 dBFS
   absolute floor **and** within ~27 dB of a 2.5 s peak-follower of the recent level. That keeps
   quiet sources (a background tab, a game's music slider, a −40 dBFS master) analysable without
   treating a noise floor or a breakdown as music.
4. `activeSeconds >= detectDurationSec` (10/12/15 s) → `finalizeWindowedConclusion()` combines
   frame votes with the final full-window estimate, writes a `Concluded` snapshot, and locks it.
5. Silence no longer changes the result. A second Detect starts over.

`AnalysisMode::Continuous` updates live, auto-recovers on ~2.2 s of silence or a detected track
change, and honours the user's Lock toggle.

---

## 6. Platform requirement worth knowing

`VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK` (the browser-only isolation) needs Windows 10 build 20348
or newer — i.e. Windows 11 for client SKUs. On older builds the capture falls back to *system
loopback*, which includes the DAW's own output. The status chip in Studio mode appends
"includes DAW" and the Settings page shows the failing HRESULT when that happens.

---

## 7. Running the tests

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target GlassKeyTests
.\build\GlassKeyTests_artefacts\Release\GlassKeyTests.exe
```

The suite synthesises chord progressions and drum patterns at 44.1/48/96 kHz and checks key,
Camelot code, tuning, BPM, chord/bass readout, the windowed Detect → Conclude → re-Detect flow,
negative controls (silence, white noise), level invariance from 0 to −70 dBFS, the ring buffer, the
theory tables, and the threaded analyzer path including a reset-during-analysis stress case. It runs headless on Linux/macOS as
well (the WASAPI smoke test is `#if defined(_WIN32)`), which is what CI uses.

Add a fixture to `Tests/DspAccuracyTests.cpp` whenever you change a constant above, and record the
before/after confidence in the PR description.
