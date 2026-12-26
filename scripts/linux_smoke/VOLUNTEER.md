# ErraSynth Linux 0.4.23 validation

Experimental build for Ubuntu 24.04 x86_64. Local verification only. The workflow does not retain downloads. It is unsigned and has no installer. There is no FX, ONNX transcription or separate mascot pack in this test. Use a separate test account, a fresh project and a low monitoring level. Avoid opening or overwriting production projects.

## Verify and try

Use only a verified local archive in an empty test directory. Run these commands from that directory. Compare the tarball SHA-256 with the job summary before continuing.

```bash
sha256sum -c SHA256SUMS &&
tar -xzf ErraSynth-*-Linux-x86_64-test-*.tar.gz &&
cd ErraSynth-*-Linux-x86_64-test-*/ &&
sha256sum -c SHA256SUMS
```

Use a normal desktop with X11 or XWayland. Audio uses ALSA. You need standard Ubuntu desktop runtime libraries for ALSA, X11 (including Xext, Xinerama, Xrender, Xrandr, Xcursor and Xcomposite), OpenGL, FreeType, Fontconfig and libstdc++. For missing libraries, share the library names and distro version. Use a native Linux x86_64 host that supports VST3.

1. Run ./Standalone/ErraSynth. Keep Modules beside the executable and Contents/Resources/Modules inside the VST3. Try Tidefold and tide_teeth with an empty user content directory. Confirm the SKIN menu lists NeuLight, Graphite, Mist and Porcelain in a clean profile. Test SAVE AS without replacing your own files. Select the output device and test MIDI note-on, sustain and release. Save and reload a preset in a test folder with spaces. Check focus, resizing and keyboard input.
2. Close Standalone. In your DAW add only the extracted `VST3` directory as a temporary scan path. Keep the entire `ErraSynth.vst3` bundle intact. If the host accepts only standard locations, use a test account and copy the bundle into `~/.vst3/` only if no ErraSynth bundle exists there.
3. Scan and load the instrument, open the editor, record a short MIDI clip, change Macro 1 and save a new test project. Close and reopen the project. Check sound, parameter recall, editor reopening and transport. Report the commit, Ubuntu version, session type, XWayland status, host/version, audio backend, sample rate, block size and minimal reproduction. No physical device, full DAW or native Wayland result is claimed by CI.
4. To remove, close the host, remove the temporary scan path or just the test copy you created, rescan and discard the extracted test directory. Settings, presets and projects live separately. Keep them unless you know they belong only to your test. Never share instance files or private sessions.

This Linux test build has no update channel. Melody detection is unavailable. Check slicing and slice MIDI export separately. A normal launch creates per-user data. Install a Chinese font such as Noto Sans CJK SC for Chinese text.

Optional local MCP requires Ubuntu's /usr/bin/python3. Keep AgentBridge beside each Modules folder. In Settings open AI AGENT, review the paths and merge the server into a trusted client. Do not overwrite existing entries. Match the port and instance ID before editing. The bridge runs as your user and can change sounds. No skill installation or draft worker is required. Remove the entry before deleting or moving the folder.

## Source and notices

Exact source and build instructions at [@REV@](https://github.com/Erraticer/errasynth/tree/@REV@) and [Linux build guide](https://github.com/Erraticer/errasynth/blob/@REV@/docs/LINUX_FIRST.md). The project includes the patches. The [build script](https://github.com/Erraticer/errasynth/blob/@REV@/scripts/linux_first.py) pins [JUCE](https://github.com/juce-framework/JUCE/tree/51a8a6d7aeae7326956d747737ccf1575e61e209), the [Vital source snapshot](https://github.com/Erraticer/errasynth/releases/download/v0.4.21/errasynth-vital-source-0.4.21.tar.gz) and [Wasmtime](https://github.com/bytecodealliance/wasmtime/tree/v49.0.1). See the included licences, notices and verification.json.
