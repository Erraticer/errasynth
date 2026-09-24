# OpenSynth

A JUCE synthesizer built on [vital](https://github.com/mtytel/vital)'s synthesis
engine, with two things vital has no equivalent of: **Serum preset import** and
**an interface an external AI agent can drive**.

GPLv3, because vital is GPLv3.

## What it does

| | |
|---|---|
| **Serum import** | `.fxp` (Serum 1) and `.SerumPreset` (Serum 2) are parsed and converted into engine state at load time — not sampled, not approximated. Also reads vital's own `.vital`. Dispatched by file content, not extension. |
| **772 host parameters** | Every engine control is registered through vital's `ValueBridge`, so a DAW can automate any of them. |
| **External control** | A TCP server on `127.0.0.1` speaks newline-delimited JSON. `tools/opensynth.py` is a zero-dependency CLI; `tools/opensynth_mcp.py` exposes the same commands as MCP tools, so an agent can set parameters, wire up modulation, load presets and play notes. |

## Building

```bash
scripts/setup-vital.sh          # rebuild the patched vital tree (see patches/)
cmake -S . -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C <build> OpenSynth_All  # → Standalone + VST3 + VST2 .dll
bash sync-build.sh              # copy the three formats to their install spots
```

Needs JUCE (`JUCE_PATH`, defaults to `../JUCE`), MSVC, and a patched vital tree —
`setup-vital.sh` builds that from the `../vital-src` snapshot.

The VST2 target additionally needs Steinberg's VST2 SDK headers, which cannot be
shipped here. See `third_party/vst2sdk/README.md`.

## Layout

```
Source/          plugin bridge, Serum converters, control server
resources/       editor assets, compiled in as BinaryData
tools/           CLI + MCP clients for the control interface
patches/         the 14 vital fork patches, and why each exists
scripts/         setup-vital.sh
sync-build.sh    install the built plugin
```

## Status

The editor is currently **vital's own UI**, compiled in from the unity-build
files in `vital/src/unity_build/`. That gave every one of the 772 parameters a
working control immediately, but it is vital's design, not ours. Replacing it
with an OpenSynth-designed editor — same functionality, our own look — is the
next piece of work.
