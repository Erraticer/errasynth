# ErraSynth Linux instrument pilot

This source experiment targets Ubuntu 24.04 x86_64. It builds the 0.4.31 instrument for Standalone and VST3. The pilot is identified by its full Git commit. It is not a stable release. Windows helpers, VST2, FX and melody transcription are excluded. Test in a disposable user account. A writable filesystem with executable files and network access to GitHub are required for the build.

## Prepare Ubuntu

Use a normal user with the following packages installed. On a fresh Ubuntu test system an administrator can install them with this command.

```bash
sudo apt-get update
sudo apt-get install --no-install-recommends build-essential clang cmake ninja-build python3 git curl libcurl4-openssl-dev ca-certificates binutils pkg-config \
  libasound2-dev libfreetype-dev libfontconfig1-dev libgl1-mesa-dev libglu1-mesa-dev mesa-common-dev \
  libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev libxrender-dev \
  xvfb xauth x11-utils
```

Runtime HTTPS requires libcurl4t64 and ca-certificates on Ubuntu 24.04. The packaging test checks each ELF for direct libcurl linkage, imported functions and HTTPS support. It does not contact the update site. The optional Bridge uses the Ubuntu system python3 (3.12) with only the standard library.

## Reproduce from public source

Run the following in Bash from a fresh directory. The filtered checkout leaves out the old fonts, other installers' dependencies, model directory and mascot packs. Check the SHA against the pilot's run before building. The copy of this guide inside a test archive records the precise source revision as `@REV@`.

```bash
git clone --no-checkout --depth=1 --single-branch --filter=blob:none --branch ci/linux-0431-release \
  https://github.com/Erraticer/errasynth.git erra-linux
cd erra-linux
git sparse-checkout set --no-cone '/*' '!/site/' '!/resources/fonts/MiSans*' '!/resources/mascots/' '!/third_party/vst2sdk/' '!/third_party/onnxruntime/' '!/resources/models/'
git checkout --detach HEAD
git rev-parse HEAD
work=$(mktemp -d "$HOME/erra-build.XXXXXXXX")
bash scripts/linux_smoke/pilot.sh "$work"
```

The script uses a fresh build root, private test profiles and Xvfb. It does not install the instrument. Set `JOBS=1` for a smaller main build. The first line reports the work directory. A completed run ends with `Verified local archive`. If it fails, keep the stage name and the first compiler or test error. Do not use an archive from an incomplete run. For the standalone target alone run `CC=clang CXX=clang++ xvfb-run -a python3 -I -B scripts/linux_first.py --output "$work" --jobs 2`. That target alone does not assemble the complete resource layout.

The full test produces `erra-pilot.*/deliver/` with a tar.gz and SHA256SUMS, and `runtime/portable.json` with the runtime checks. Read scripts/linux_smoke/VOLUNTEER.md in the source tree or the archive README. Local validation reads the extracted directory with a new HOME. CI additionally denies access to its temporary source and dependency build directories while launching the extracted application and VST3. An approved verification run can retain a short-lived GitHub Actions review artifact. Sign in to GitHub to retrieve it while available. This is not an automatic release.

## From the paired source archives

For a partial download, compare each archive digest with its own line in SHA256SUMS. For the complete listed set, run `sha256sum -c SHA256SUMS`. Extract the project-source and patched-source archives into separate new directories outside existing Git checkouts. Run `sha256sum -c SHA256SUMS` in each extracted root before running anything. Both SOURCE_REVISION files must be identical. From project-source run the following with your actual absolute path.

```bash
export ERRA_PATCHED_SOURCE="/absolute/path/to/the-extracted-patched-source"
work=$(mktemp -d "$HOME/erra-build.XXXXXXXX")
bash scripts/linux_smoke/pilot.sh "$work"
```

JUCE and Vital are patched already. This route downloads only the pinned Wasmtime C API. If building just the instrument targets, use `CC=clang CXX=clang++ xvfb-run -a python3 -I -B scripts/linux_first.py --vst3 --output "$work"` instead. Builds carry a fresh timestamp. Verify each build against its own hashes, not a byte-for-byte match across machines.

## Feedback and removal

See the trial README for installation and removal. Report the full commit, Ubuntu version, X11 or XWayland, DAW/version, audio backend, rate and buffer, steps and expected versus actual behavior. For a build failure, include the stage from status.json and the first error in build.log. For runtime failure include the executable exit code, the last relevant terminal lines and which format you tested. Redact names and private paths. Never send instance files, tokens, user settings, projects or samples. The SHA256 manifest checks integrity, not author identity.

## Source and licences

- Project code and bundled DSP sources are in this commit. Keep the repository notices and licence texts. The upstream `NOTICE.md` covers additional platforms and files outside this pilot.
- `scripts/linux_first.py` pins JUCE 8.0.6 at `51a8a6d7aeae7326956d747737ccf1575e61e209`, the original Vital snapshot from ErraSynth v0.4.21 and Wasmtime 49.0.1 x86_64 Linux C API. It checks archive sizes and SHA256, applies this tree's JUCE and Vital patches, and verifies the patched engine inventory. The old release's patch is not used.
- The test layout includes the GPLv3 and AGPLv3 texts, JUCE, VST3 SDK, Vital, kissfft, concurrentqueue, zstd, Wasmtime and font notices. The four unused upstream logo resources are replaced with neutral generated shapes. The build embeds Lato, Montserrat and Droid Sans Mono only. Legacy skin font choices fall back to Lato. User presets, offline compiler packages, ModuleKit and ONNX models are excluded. The six supplied WASM effects are tested with their original case-sensitive resource names.
- This workflow is for personal builds and testing. Before redistributing binaries, review corresponding sources, licence notices, module tooling and artwork for the exact output. No redistribution approval is implied.

## Corresponding source set

The short-lived CI set has three archives and a three-entry SHA256SUMS. The public set for the lightweight instrument has four archives and a four-entry SHA256SUMS. The fourth archive is the unchanged upstream `wasmtime-v49.0.1-src.tar.gz`, 201445354 bytes, SHA256 `147eef284463082a854138e294df5cd48aef46ee3d9b6b5adb8de482127377c3`. Its source link and build instructions are in `licences/supplement/WASMTIME-SOURCE.md` inside the program archive. If you choose the edition with Sessions, check that download against `SHA256SUMS-With-Sessions.txt`.

The read-only extraction test uses the five files from tools/pack_agent_bridge.py in each format. Under an isolated account, run python3 -I -B Standalone/AgentBridge/tools/errasynth_mcp.py --discover after launching Standalone. Verify the intended instance and reuse its exact session arguments. A new process gets a new ID. The VST3 Bridge lives in Contents/Resources/AgentBridge. Do not point CI at an existing project.
