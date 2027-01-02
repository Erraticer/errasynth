# ErraSynth 0.4.32 macOS Beta 1 (experimental)

Public product baseline: `999d48beaf11354d5b67d21aeb8072294ba9ea2a`. The Mac build revision is recorded separately in VERSION.txt. The included instrument Bridge is 1.15.2.

Use a fresh tree. The minimum target is macOS 13.0. Use a native shell and Python 3.10 or later, Git, Xcode command line tools, CMake and Ninja. The app does not include a Python interpreter. Do not install anything or use production DAW sessions for the automated test.

In a complete source kit run `bash build-macos.sh --verify`, then `bash build-macos.sh --jobs 2 --fx --all-formats --probes --fetch`. The second command downloads the pinned Wasmtime C API if missing. Offline builds may instead supply the matching archive in deps. Each invocation has a fresh runs/mac-* folder. --build-only explicitly skips resources and final ad hoc staging. The private reports contain absolute paths. Never publish them. From a checkout, pack-macos-source.sh expects matching patched JUCE and unmodified vital-src siblings and a new output path ending in .tar.gz. Do not unpack into an existing installation.

The six products are the ErraSynth and ErraSynth FX app, VST3 and AU. Preserve the complete bundles. Inside each instrument, run Python with separate arguments `-I -B` and the absolute path ending in `Contents/Resources/AgentBridge/tools/errasynth_mcp.py`. Check --version first. Use --discover only in your own isolated session, do not share instance files. FX has no duplicate bridge. No Windows skill installer, draft worker, ONNX transcription, automatic installation or system registration. A sandboxed DAW may not expose its instances. The local launcher does not require a signing identity. Ad hoc builds are not Developer ID signed or notarized. If macOS blocks one, stop and report the message without changing security settings.

The AU checks cover bundle metadata only. Hardware audio and real DAW compatibility remain unverified. The optional [Sessions library](https://errasynth.pages.dev/#sessions) is separate. Existing owners of the full 1,616 presets can reuse their files. Public distribution also requires the exact sources, dependencies and notices corresponding to the tested build.

## Corresponding sources and notices

Keep the matching project archive (including manifest.json, patched JUCE, pristine Vital, patches, Faust sources, metadata and build scripts), wasmtime-v49.0.1-src.tar.gz and SHA256SUMS with the bundle zip. Restore on a fresh path. Compare each download with its exact entry in the published five-entry SHA256SUMS. The complete set contains two ZIPs, two source archives and the shared Wasmtime source. The official static C API comes from https://github.com/bytecodealliance/wasmtime/releases/tag/v49.0.1 and is pinned separately per architecture by scripts/mac_build.py. The paired upstream vendored source archive has SHA256 147eef284463082a854138e294df5cd48aef46ee3d9b6b5adb8de482127377c3. For an independent source build, use its vendored Cargo configuration and Rust toolchain, configure crates/c-api in Release with CMake, Ninja and WASMTIME_TARGET=aarch64-apple-darwin or x86_64-apple-darwin, then build the install target into a fresh prefix. An independent build may differ from the pinned upstream package.

The zip includes licences/ for the project, JUCE, Vital, zstd, fonts and Wasmtime. In the source archive see opensynth/docs/mac-licences/ for Wasmtime dependency notices and the workspace inventory (a superset of linked components), Faust library notices, and module-specific terms. MIT-modules.txt covers color_machine, duck_shape, glitch_crush and lofi_tape DSP. Tidefold and tide_teeth DSP follow the project GPLv3 terms. Retain the source and module metadata. Windows-only runtime components mentioned in the general NOTICE are not shipped in these Mac binaries.

## Rebuild the preview

Download the architecture-specific binary ZIP, matching -source.tar.gz and checksum table. The separately shared upstream Wasmtime source is common to both architectures. Verify its digest above independently. In a fresh directory on the matching native Mac, run:

    grep -F "  ErraSynth-0.4.32-macOS-$(uname -m)-experiment-source.tar.gz" SHA256SUMS | shasum -a 256 -c -
    tar -xzf ErraSynth-0.4.32-macOS-$(uname -m)-experiment-source.tar.gz
    cd ErraSynth-source
    python3 --version
    bash build-macos.sh --verify
    bash build-macos.sh --jobs 2 --fx --all-formats --probes --fetch

The supplied source tree is self-contained except for the pinned static C API archive. The separate upstream source is for source availability. Do not put the large vendored source archive into deps. Each local build writes a separate runs/mac-*/ErraSynth-0.4.32-macOS-<arch>.zip. The CI-only VST3 host is available at the build commit in VERSION.txt. Rebuilds can differ in timestamps, ad hoc seals and local provenance.

The external panel checks for a Python file in Homebrew ARM, /usr/local/bin and /usr/bin order. This is a path check only. An Apple developer tools stub may exist without a working interpreter. Verify the chosen interpreter with --version, then run the packaged script with -I -B -X utf8 and --version. Use an explicit working Python 3.10+ executable in the MCP client if needed. Keep the full bundle intact. Choose COPY PROMPT in AI → External Agent. Ask a trusted assistant on the same computer and account to confirm the instance ID, type and version first. COPY MCP CONFIG is optional. For FX, configure the instrument Bridge and then copy the prompt from the target FX. Refresh the prompt after reopening. Never paste instance listings or local paths into a public report.
