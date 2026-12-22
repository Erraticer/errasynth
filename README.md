# ErraSynth

A JUCE synthesizer built on [vital](https://github.com/mtytel/vital)'s synthesis
engine, with three things vital does not have: **Serum preset import**, **its own
editor**, and **an interface an external AI agent can drive**.

## License

**ErraSynth is free software under the GNU General Public License, version 3
(GPLv3).** The full text is in [`LICENSE`](LICENSE).

That is not a preference, it is forced by what the binary is made of. ErraSynth
compiles in a fork of the [vital](https://github.com/mtytel/vital) synthesis
engine — vital's DSP, its parameter tree, its modulation matrix, its preset
load/save — and vital is GPLv3 (© Matt Tytel and the vital contributors). A work
that links GPLv3 code into one distributed product has to be GPLv3 as a whole, so
**everything here — ErraSynth's own code plus the embedded engine — is under the
same GPLv3**, and nothing in the repo is offered under a different or more
permissive license.

One further term follows from a dependency: **JUCE 8 is AGPLv3** (or commercial —
this project uses the AGPLv3 option). Combining AGPLv3 and GPLv3 code is allowed,
and the combined work inherits AGPLv3 section 13: if you modify this program and
let other people use it **over a network**, you have to offer them the modified
source. Running it locally, in a DAW, as intended, asks nothing extra of you.

Two directories hold third-party material that is **not** covered by that
`LICENSE` and is not ours to relicense:

| path | what | licensing |
|---|---|---|
| `third_party/vst2sdk/` | Steinberg's VST2 SDK headers | **not tracked** — Steinberg's terms forbid redistribution, so you supply your own. See `third_party/vst2sdk/README.md`. |
| `resources/fonts/` | the five UI fonts | Apache 2.0 / SIL OFL 1.1, each under its own terms. See `resources/fonts/README.md`. |

## What it does

| | |
|---|---|
| **Serum import** | `.fxp` (Serum 1) and `.SerumPreset` (Serum 2) are parsed and converted into engine state at load time — not sampled, not approximated. Also reads vital's own `.vital`. Dispatched by file content, not extension. **[What that does and does not mean →](docs/FORMAT-INTEROP.md)** |
| **874 host parameters** | Every engine control is registered through vital's `ValueBridge`, so a DAW can automate any of them. |
| **External control** | A TCP server on `127.0.0.1` speaks newline-delimited JSON. `tools/errasynth.py` is a zero-dependency CLI; `tools/errasynth_mcp.py` exposes the same commands as MCP tools, so an agent can set parameters, wire up modulation, load presets and play notes. |

ErraSynth is not affiliated with, endorsed by, or sponsored by Xfer Records.
"Serum" is a trademark of Xfer Records and appears here only to say which files
can be imported.

## Build a custom effect / 制作自定义效果器

Open **MODULES → FAUST GUIDE** or use the [Faust quick start](faust/README.md).
See [four factory examples](faust/src/) and the [guide for external agents](faust/AGENT.md).
To export a lightweight kit run `python tools/pack_module_kit.py --zip ModuleKit.zip`.
For a kit that installs offline, first run `npm ci --ignore-scripts` in `faust/`.
From the repository root pass `--offline-cache "$(npm config get cache)"` to the packer.
Release scripts also accept that path via `ERRA_MODULE_KIT_NPM_CACHE`. The packer verifies
only the locked npm archives and rewrites the exported lockfile to local paths.
Node.js 18+ and npm are still required on the target machine.

[中文模块作者手册](faust/AUTHORING.md) · [自定义模块界面](faust/UI_GUIDE.md) · [外部 Agent 开发流程](faust/AGENT.md)

## Building

Windows:

```bash
scripts/setup-vital.sh            # rebuild the patched vital tree (see patches/)
cmake -S . -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C <build> ErraSynth_All    # → Standalone + VST3 + VST2 .dll
bash sync-build.sh                # copy the three formats to their install spots
```

macOS — one command, and it needs neither an Apple developer account nor a
signing step (the build is unsigned on purpose):

```bash
./build-macos.sh                  # → out/ErraSynth-macOS-<arch>.zip
./build-macos.sh --universal      # arm64 + x86_64 in one binary
```

It checks the toolchain, fetches wasmtime's macOS static library, runs
`setup-vital.sh`, configures with `-DVITAL_SRC`, builds, and packs the three
bundles. Windows ships VST3 + VST2 + Standalone; **macOS ships VST3 + AU +
Standalone and no VST2** — new hosts there read VST3 and Logic and GarageBand
read AU only, so a plain `.dll` would reach nothing, and leaving it out also
keeps Steinberg's headers out of the macOS bundle. `ERRA_PLUGIN_FORMATS` near
the top of `CMakeLists.txt` is where that list comes from.

Both need JUCE (`JUCE_PATH`, defaults to `../JUCE`), a C++17 compiler, and a
patched vital tree — `setup-vital.sh` builds that from the `../vital-src`
snapshot. JUCE and `vital-src` both live *outside* this repository, so a machine
that has neither needs `pack-macos-source.sh`, which assembles them plus this
tree into one archive.

`VITAL_SRC` is overridable (`-DVITAL_SRC=<path>`, or the environment variable of
the same name). Windows keeps the default `D:/vital` because MAX_PATH truncates
the obj file names ninja derives from these paths; macOS has no such limit and
gets `../vital`.

vital publishes no tags, so the snapshot cannot be named by revision — only by
the content fingerprint `setup-vital.sh --verify-snapshot` recomputes. Source
releases therefore carry `errasynth-vital-source-<version>.tar.gz`: the exact
snapshot, the patch and the setup script in one archive that rebuilds the tree
the binaries were compiled from (GPLv3 §6). `scripts/pack-vital-source.sh`
produces and self-verifies it; it needs no `vital-src` of your own because the
archive already contains one.

### The VST2 build needs headers this repo cannot ship

`CMakeLists.txt` asks for VST2 on Windows only, but the VST2 interface headers
Steinberg requires are **not in the repo**: `third_party/vst2sdk/pluginterfaces/`
is listed in `.gitignore`, because Steinberg's VST2 terms forbid redistribution
and this project is GPLv3. A fresh clone therefore has a `third_party/vst2sdk/`
with no `pluginterfaces/` in it, and the VST2 `.dll` cannot be built until you put
the headers there yourself — `aeffect.h`, `aeffectx.h` and `vstfxstore.h` in
`third_party/vst2sdk/pluginterfaces/vst2.x/`. **`third_party/vst2sdk/README.md`
gives the source and the checksums.** A fresh clone configures and builds
VST3 + Standalone without them: `CMakeLists.txt` checks for `aeffect.h` and
`aeffectx.h` and only adds the VST target when both are present. Add the headers
and reconfigure to get the `.dll` as well — no flag, no edit, and this machine's
three-format build is unaffected.

## Layout

```
Source/          plugin bridge, Serum converters, control server
Source/ui/       the ErraSynth editor — ten tabbed pages, FX pedals, AI chat
Source/Transcribe/  sample-to-MIDI, Basic Pitch on ONNX Runtime
resources/       editor assets, compiled in as BinaryData
tools/           the control-interface CLI and MCP server, and their probes
faust/           DSP modules written in Faust, compiled to wasm
patches/         the two forks as patches — vital (80-odd files) and JUCE (3)
scripts/         setup-vital.sh, pack-vital-source.sh, sync-public.sh
site/            the product page, built by site/build.py
installer/       the Windows installer's Inno Setup scripts
third_party/     ONNX Runtime, wasmtime, and VST2 headers that are not shipped
sync-build.sh    install the built plugin
LICENSE          GPLv3 — covers the whole product
```

## Docs

`docs/` is the part you are meant to read, and it assumes you do not have this
machine: the macOS build steps (`docs/MACOS_BUILD.md`), the two format specs you
need to write your own skin or mascot (`docs/SKIN_FORMAT.md`,
`docs/MASCOT_FORMAT.md`), preset delivery rules, the VST3 MIDI CC mapping, and
`docs/PRODUCT_BRIEF.md` — the one file to read before describing this product to
anyone else.

`_notes/` is the opposite, and it is **not in this repository**. It is the
working notebook — plans for features that are not built yet, per-branch
measurements, hand-offs written for one particular person. Source comments cite
it by full path, `_notes/docs/<name>.md`, so a reference you cannot open points
at the notebook rather than at a file someone forgot to commit. That is
deliberate: an unshipped plan is a promise, and promises do not belong in a
public tree.

## Status

The editor is **ours**. `Source/ui/` is ~103k lines across 50 files, drawn by
`ErraSynthEditor` — the editor `createEditor()` returns. Ten tabbed pages —
**AI**, **OSC**, **SAMPLE**, **FX**, **MODULES**, **MATRIX**, **ROLL**, **REC**,
**TRANSCRIBE**, **PRESETS** — over an effect-chain pedal board, and every control
on them is generated from the engine's parameter table, so no parameter can be
left without one. (The FX plug-in builds from the same sources with four of
those pages — FX, MODULES, MATRIX, PRESETS.) The **AI** page is a chat that drives
the synth: each tool call
the model makes is translated into the same flat JSON line an external TCP client
would send and dispatched through `ControlServer`, so range clamping, enum
handling and modulation wiring behave the same whoever is calling.

vital is used as the **synthesis engine only** — its DSP, its parameters, its
modulation matrix, its load/save. vital's own editor is still compiled into the
binary (the `src/unity_build/interface_*.cpp` entry points in `CMakeLists.txt`)
but it is never drawn: it is dead code kept alive so the patched tree builds, and
every pixel on screen comes from `Source/ui/`.

## History

[`CHANGELOG.md`](CHANGELOG.md) covers the four months from the first commit to
the current release, organised by phase rather than by version number — the
project has never had a `0.1` or a `0.2`, so inventing them would be a lie in
the one file people consult to find out what happened. Each phase names the
commits that carried it, and those hashes resolve here: this is the tree the
work happened in, not a copy of it. The changelog's last section lists the
commands that check its claims, row by row.

Four releases have shipped: `v0.4.0` (2026-12-08, first joint release of the
synth and the FX product), `v0.4.1` (2026-12-12, an installer that probes before
it writes and names whatever is holding the files), `v0.4.2` (2026-12-13,
external-agent control-port, security and tooling fixes) and `v0.4.3` (2026-12-16,
live audio listen and cursor/hover fixes). Each tag sits on the commit the
installers were built from, so `git checkout v0.4.3` gives you the source those
binaries came from, not a later state of the tree. Per-release notes are in
[`docs/release-notes/`](docs/release-notes/).

## Contributing

**Pull requests are welcome.** Small fixes, tests, documentation and translations
can go straight to a PR. For a new feature or a change to the sound engine,
preset format or Agent interface, please [discuss the idea first](https://github.com/Erraticer/errasynth/issues/new/choose).

See [CONTRIBUTING.md](CONTRIBUTING.md) for a first contribution, build checks
and what to include in a review. You can also [report a bug](https://github.com/Erraticer/errasynth/issues/new?template=bug_report.yml)
or [suggest a feature](https://github.com/Erraticer/errasynth/issues/new?template=feature_request.yml).

欢迎提交 PR、报告问题和提出建议。中文和英文都可以。小修复可以直接提交，
新功能或影响音色、预设兼容性、Agent 接口的改动，请先开 Issue 讨论。

If you want ErraSynth to behave differently for yourself, fork it — the GPLv3
grants you that right, and the section above tells you how to build it. If you
publish a modified build, keep it under the same licence and under your own name:
the licence covers the code, not the name "ErraSynth".
