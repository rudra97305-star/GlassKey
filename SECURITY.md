# Security

## What GlassKey does with audio

GlassKey captures audio for analysis only. Captured audio is held in an in-memory ring buffer
(about 5.4 seconds), analysed on a background thread, and discarded — nothing is written to disk,
transmitted, or persisted between sessions. Plugin state saved by the host contains only
preferences (source mode, target process/device, detection window, enharmonic mode, BPM
multiplier, compact mode).

Network access: none. `JUCE_USE_CURL` and `JUCE_WEB_BROWSER` are both compiled out.

## Platform surface

* The Windows build uses WASAPI process loopback, `IAudioSessionManager2` and `IAudioMeterInformation`
  to find which process is playing. It reads process names and PIDs; it does not inspect process
  memory or files.
* `installer/Install_GlassKey.ps1` copies files into `C:\Program Files\Common Files\VST3` and
  `%LOCALAPPDATA%\Programs\GlassKey`, elevating only when that directory is not writable. Verify
  the script before running it — that is good practice for any installer.
* `CMakeLists.txt` pins JUCE 8.0.6 by SHA-256 so a build cannot silently pick up different code.

## Reporting

Please open a private security advisory (Security → Report a vulnerability) rather than a public
issue, and include the GlassKey version, Windows build number, and reproduction steps.
