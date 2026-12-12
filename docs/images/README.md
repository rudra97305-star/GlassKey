# Screenshots

These images are referenced by [`../../README.md`](../../README.md) and are the visual reference for
the plugin's layout. They are rendered from the real editor, not mocked up, so **regenerate them in
the same PR** as any change that moves, restyles or restates something on screen.

| File | Shows |
| --- | --- |
| `studio-view.png` | Studio mode after a completed **Detect → Concluded** run: hero key card (`F# Minor`, `11A`, `FINAL RESULT`, tuning/confidence/lock chips), **Tempo & Capture** card (128 BPM, beat ring, `/2`, `1x`, `x2`, `TAP`, `Detect Again`), **Scale & Harmonics** card (chord/bass/tuning chips, 2-octave piano roll, live 12-note chroma), **Recent Activity** history, and the right-hand conclusion column (relative key, runner-up, confidences, status, Copy/Reset/Pin). The source chip at the top-right names the live capture source |
| `mini-bar.png` | Collapsed Mini Bar: key, Camelot badge, relative key, BPM, beat ring, `/2`, `x2`, Copy, Re-Detect and Expand, for pinning next to a browser window |

## Regenerating

`GlassKeyPreview` is a console app that instantiates the plugin, feeds it synthetic audio, seeds one
history entry, runs a full 12 s Detect session on an **F# Minor @ 128 BPM** fixture, and snapshots the
editor to PNG. The snapshot is taken at the end of the session, so anything that depends on the last
analysed chord can legitimately differ if the DSP changes — regenerate rather than hand-edit. It needs no audio device, browser or DAW — only a working GUI toolkit for the platform.

```powershell
# Windows
cmake -S . -B build -A x64
cmake --build build --config Release --target GlassKeyPreview
.\build\GlassKeyPreview_artefacts\Release\GlassKeyPreview.exe docs\images\studio-view.png docs\images\mini-bar.png
```

```bash
# Linux/macOS (needs libfreetype + X11 headers to build the GUI modules)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target GlassKeyPreview
./build/GlassKeyPreview_artefacts/Release/GlassKeyPreview docs/images/studio-view.png docs/images/mini-bar.png
```

With no arguments it writes `ui_preview.png` into the current working directory. The content is
deterministic: same fonts in, same PNG out, so a diff means the UI actually changed.

Keep the images at their natural size (`createComponentSnapshot` at the editor's own bounds) —
scaling them makes it impossible to review spacing in a PR.
