# Contributing to GlassKey

Thanks for taking a look. GlassKey is a Windows VST3/Standalone analyzer, but the DSP half is
plain C++20 and builds anywhere — most contributions don't need a Windows machine.

## Build and test

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target GlassKey_VST3 GlassKey_Standalone GlassKeyTests
.\build\GlassKeyTests_artefacts\Release\GlassKeyTests.exe
```

DSP-only (any OS, no plugin/C++ GUI dependencies need to be built):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DGLASSKEY_BUILD_PLUGIN=OFF -DGLASSKEY_BUILD_PREVIEW=OFF
cmake --build build --target GlassKeyTests
./build/GlassKeyTests_artefacts/Release/GlassKeyTests
```

The test binary exits non-zero on failure, which is what CI (`dsp-tests`) runs.

## Ground rules

* **Read [`docs/DSP.md`](docs/DSP.md) first** if you touch `Source/DSP/`. It documents the thread
  model and every tuning constant.
* **Detector state is analysis-thread-only.** Never reset `KeyDetector`/`BpmDetector` from the
  message thread; raise a flag and let `AudioAnalyzer::run()` do it (see `resetAnalysis()`).
* **Changing a DSP constant needs a test run.** Add or extend a fixture in
  `Tests/DspAccuracyTests.cpp` and include before/after numbers in the PR description.
* **No new magic numbers.** Give tuning values a named `constexpr` with a comment and add them to
  the table in `docs/DSP.md`.
* Keep the audio path allocation-free and lock-free: `processBlock()` runs on the DAW's audio
  thread.

## Versioning

`VERSION` is the single source of truth. `CMakeLists.txt`, the About panel and the installer read
it; the Windows `VERSIONINFO` resource is generated from `Source/Resources/GlassKeyVersion.rc.in` at
configure time, and CI fails if the template or `VERSION` (which must be `MAJOR.MINOR.PATCH`) drifts.
A release is a `VERSION` bump, a `## x.y.z` entry in `CHANGELOG.md`, and a matching `v*` tag — see
the README. Everything else goes under `## Unreleased`.

## Platform code

`Source/Audio/WindowsLoopbackCapture.cpp` and `Source/Audio/ProcessAudioEnumerator.cpp` are
`#ifdef _WIN32` with non-Windows stubs so the test target still links. If you add platform code,
keep the stub side compiling.

## Licensing

GlassKey is AGPLv3. By contributing you agree your changes can be distributed under that licence.
