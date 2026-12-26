# ErraSynth Linux first build

Target Ubuntu 24.04 x86_64, ErraSynth 0.4.23 with the Linux validation patch. The build still uses the pinned 0.4.21 Vital source archive. Both binaries must contain NeuLight, Graphite, Mist and Porcelain. This is experimental source work. Native compilation, audio and host support are pending. No installer is provided. The first target is the instrument. FX is out of scope. The transcription command and page return an unavailable message without writing any notes. The Windows ONNX loader, model and DLL are excluded.

## Build

Use a clean checkout with the patch applied and a writable build location outside the checkout. The first build uses Clang, Ninja, CMake 3.22+, Python 3.10+, Git, curl, GNU binutils and pkg-config. On Ubuntu, check for these development packages before starting.

```text
build-essential clang cmake ninja-build python3 git curl binutils pkg-config
libasound2-dev libfreetype-dev libfontconfig1-dev libgl1-mesa-dev
libglu1-mesa-dev mesa-common-dev libx11-dev libxcomposite-dev libxcursor-dev
libxext-dev libxinerama-dev libxrandr-dev libxrender-dev
```

Run at the repository root in Bash. Use a new folder for every attempt. Add `--jobs 1` on a memory-constrained machine.

```bash
set -o pipefail
run=$(mktemp -d "$HOME/erra-linux.XXXXXXXX")
echo "$run"
git rev-parse HEAD | tee "$run/revision.txt"
CC=clang CXX=clang++ python3 -I -B scripts/linux_first.py --output "$run" 2>&1 | tee "$run/build.log"
```

Add `--vst3` after `--output "$run"` for a fresh run that builds Standalone first, then the instrument VST3. An X server may be needed when JUCE generates VST3 metadata. A disposable headless runner can use `xvfb-run -a` with Xvfb and xauth. Each attempt writes `erra-linux-*/status.json`. Check for `built` and the expected product hashes. Under that same directory the executable is `build/ErraSynth_artefacts/Release/Standalone/ErraSynth`. The optional bundle is `build/ErraSynth_artefacts/Release/VST3/ErraSynth.vst3`. The script checks ELF architecture and rejects a dynamic Wasmtime or ONNX runtime dependency. It never installs or launches a product.

## Inputs and offline use

The script fetches public files into the new directory and checks sizes and SHA-256 before extraction. It checks the three patch hashes and the complete patched 444-file engine inventory. To avoid downloading during a build, add `--cache /path/to/cache`. Prepare that directory with these exact entries.

- `JUCE/` is a locally complete Git repository containing commit `51a8a6d7aeae7326956d747737ccf1575e61e209` from [JUCE](https://github.com/juce-framework/JUCE/commit/51a8a6d7aeae7326956d747737ccf1575e61e209). The script checks out and patches its own copy.
- [errasynth-vital-source-0.4.21.tar.gz](https://github.com/Erraticer/errasynth/releases/download/v0.4.21/errasynth-vital-source-0.4.21.tar.gz) contains the original sources. The script applies the project and Linux patches once.
- [wasmtime-v49.0.1-x86_64-linux-c-api.tar.xz](https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/wasmtime-v49.0.1-x86_64-linux-c-api.tar.xz) supplies matching headers and the static library. Its SHA-256 is `23673625780d920fad2d39550b533484c811ae52ed03bdf81d3abc34f68cb7de`.

To check inputs without a Linux compiler, add `--prepare-only`. A missing or changed cache item stops the run. This mode only reports `inputs_verified`.

## Verify on a real desktop

Use a separate test account and an empty project. Record the distro, CPU, desktop, compositor, session, actual window backend, audio device/backend, sample rate, block size and host version. Keep separate results for the following cases.

1. On X11, open Standalone and check the window, keyboard, pointer, scale, MIDI notes, sustain, note releases, output device, sound and saving/reloading a preset under a writable path containing spaces and non-ASCII text. Check that a failed transcription leaves existing notes in place. Record any stale update or platform prompts.
2. On a Wayland desktop with XWayland, verify the actual X11 client window using `xprop` or compositor diagnostics. The pinned JUCE branch uses X11. A Wayland session alone does not prove native Wayland support. Xvfb is a virtual X server.
3. Native Wayland remains unverified. Record a separate result only if a native window backend can be demonstrated without XWayland. A missing display or failed connection is a useful diagnostic.
4. For VST3, point a Linux x86_64 test host at the bundle's parent directory. Check scanning, instrument identity, editor embedding, focus, resize, MIDI and audio, closing/reopening the editor, and saving/reloading the project. Record both the host and plugin window backends.

Return the revision and patch digest, status.json, tool versions, first failing stage, first error with nearby lines, and minimal reproduction steps. Redact personal paths, project names and credentials. Do not include instance cards or private audio.

## Headless checks after a source build

Install x11-utils, xvfb and xauth. From the checkout root, run the following with the exact build directory printed by the helper. Use solo for an instrument-only build.

```bash
CXX=clang++ bash scripts/linux_smoke/run-xvfb.sh /path/to/erra-linux-XXXXXXXX both
```

Checks use a temporary home and Xvfb. They verify a visible window, the native control session, a preset round trip, audio rendering, and VST3 initialization in a minimal loader. Real-time audio devices, native Wayland sessions and DAW project recall require separate testing.
