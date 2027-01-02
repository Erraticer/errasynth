# ErraSynth 0.4.32 Linux instrument pilot

Use this experimental instrument on Ubuntu 24.04 x86_64 in a separate test account. Source revision `@REV@`. No installer is included. The Linux update check uses system libcurl.so.4 with HTTPS and the system CA certificates. It does not install updates. Do not replace a production plug-in or open your only copy of a project. The VST3 uses the usual ErraSynth instrument identifier.

The lightweight program includes the Python Bridge and omits the optional Sessions library. If you already have all 1,616 presets, keep using them. Otherwise choose the edition with Sessions or download the [separate library](https://errasynth.pages.dev/#sessions). Back up your own presets before importing. The [Linux download page](https://errasynth.pages.dev/#linux-x86_64) is also the destination for update notices.

## Check and run

If you downloaded just the binary archive, compare its digest individually with the matching entry in the published SHA256SUMS. For all files listed in your manifest, run `sha256sum -c SHA256SUMS` in their folder.

From your completed build's `deliver` directory run `sha256sum -c SHA256SUMS` and compare the archive digest with the build record. Extract the tar.gz with Archive Manager to a new empty folder in your home directory. Open a terminal in the extracted folder containing Standalone, VST3 and README.md. Run the following as a normal user.

```bash
sha256sum -c SHA256SUMS
realpath VST3
./Standalone/ErraSynth
```

Keep Standalone/Modules and Standalone/AgentBridge beside the executable. On X11 select an ALSA device, start with low output volume and test note-on, sustain and release. An XWayland session may work. Native Wayland, JACK, direct PipeWire and physical devices are unverified. Use the default sound or import your own copy. In Settings select a writable content folder outside this directory. The default is ErraSynth under your documents folder. Melody transcription is unavailable.

## Try VST3

Point a Linux VST3 host at the absolute VST3 directory printed above, then rescan. If the host requires `~/.vst3`, close it first. Copy the entire `VST3/ErraSynth.vst3` bundle only if there is no existing installation or symlink of that name. Never move the .so alone. Keep Contents/Resources and its Modules, AgentBridge and moduleinfo.json intact. The host supplies audio and MIDI. Try one instance, then five. Open the editor, load a sound and Tidefold, change Macro 1, save a new project, quit and reopen. Compare notes, parameter and rack state. Automated tests use a small host and an in-memory restore.

Use the standard Ubuntu desktop runtime libraries for ALSA, OpenGL, Fontconfig, FreeType, libatomic, libstdc++, glibc, libgcc and X11 including Xext, Xrender, Xcursor, Xinerama and Xrandr. Inspect `runtime/portable.json` in your build for linked libraries. Some display libraries are opened at runtime. Optional Chinese fallback uses Noto Sans CJK. Local control requires Python 3.10 or later. In AI → External Agent, check the paths and choose COPY PROMPT. Ask a trusted desktop assistant on this computer under the same account to confirm the instance ID, type and version before editing. COPY MCP CONFIG is optional. Copy a new prompt after reopening and update client paths if the directory moves. The application exposes local control that can edit sounds. Do not share instance cards, credentials or personal files. Confirm the intended instance before any edits. No external client is required for normal playback.

## Confirm the loaded copy

Open Settings and select the version and PATH button. Check the loaded file before replacing a plug-in. If no path is shown, use the host's plug-in list or the launch path. Keep personal paths private. Finding Python and Bridge files does not establish a connection. Use COPY SUPPORT SUMMARY for a five-line report and check what was pasted before sharing.

## Remove or report

Close the app and DAW. Remove the trial scan path, remove only a bundle you copied for this trial, then rescan. Remove this trial folder when finished. Keep your user settings, projects and preset library. No system services are installed.

For a report include the revision, Ubuntu and DAW versions, X11 or XWayland, ALSA routing, sample rate, buffer, reproduction steps and the first error. Redact private paths. Do not include personal sounds or raw configuration. See SOURCE.md and licences for inputs.
