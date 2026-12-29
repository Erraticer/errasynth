# Fork patches for vital

ErraSynth compiles [vital](https://github.com/mtytel/vital) (GPLv3, © Matt Tytel)
as its synthesis engine and, since 2026-09-24, also as its editor UI.

Vital is **not vendored** into this repo. CMake compiles a pre-built copy that
sits outside it:

```cmake
# CMakeLists.txt:12
set(VITAL_SRC "D:/vital")
```

That outside copy is an unmodified vital snapshot plus the fork patch in
`vital-errasynth.patch` (80-odd files at the time of writing — the number moves
whenever another worktree edits `D:/vital`, so the script's own output is the
authoritative one, not this line). Before this file existed, those patches lived
*only* inside `D:/vital` — deleting it, reinstalling Windows or moving to another
machine would have silently thrown them away, and the build would break with
~200 `glEnable` undeclared errors.

## Rebuilding the tree

```bash
scripts/setup-vital.sh            # build D:/vital from the snapshot + patches
scripts/setup-vital.sh --check    # verify the patch applies, write nothing
VITAL_DST=/c/vital scripts/setup-vital.sh    # somewhere else
```

The snapshot it patches against is `serum-synth/vital-src` (a full vital
checkout: `src/`, `fonts/`, `icons/`, `tunings/`, `default.vitalskin`).
Override with `VITAL_SRC=...`.

### Which snapshot, exactly — a fingerprint, because there is no version

Vital upstream publishes **no tags and no releases** on GitHub (checked
2026-12-08: both listings are empty), so "the commit this patch was written
against" is not something a human can look up in a release list. The plugin
version inside the snapshot — `#define JucePlugin_VersionString "1.0.6"` in
`plugin/JuceLibraryCode/JucePluginDefines.h` — labels a release, not a commit,
and says nothing about which lines the hunks expect.

So the snapshot is identified by the sha256 of every file under `src/`, sorted
by path and hashed again as a manifest:

```bash
cd serum-synth/vital-src
find src -type f | sort | while IFS= read -r f; do sha256sum "$f"; done | sha256sum
# 15c2bb7b160cc41e3edd0173c64eeb49d8ad1e259ebb901146cd2b00ac18181b
```

Measured twice, 2026-11-22 and 2026-12-08, same value. `setup-vital.sh`
carries it as `EXPECTED_SNAPSHOT_FINGERPRINT` and can assert it without building
anything:

```bash
scripts/setup-vital.sh --verify-snapshot      # exit 1 if this is not that snapshot
```

⚠ Do **not** compute it as `find -print0 | xargs -0 sha256sum | sha256sum`.
`xargs` inherits the shell's environment; when that environment is large it dies
with `environment is too large for exec`, `sha256sum` then receives no arguments
and prints the hash of **empty input** (`e3b0c442…`), and the pipeline still
exits 0. That failure mode produces a confident, wrong fingerprint. The
`while read` form above has no way to fail that quietly.

## What the patches do

Three groups by reason, not by size. This is a summary and it drifts — the
counts below were last checked against the regeneration output, and that output
is the authoritative list.

**The engine is not untouched.** An earlier version of this file said the
patches made "no functional changes", which was already false when it was
written: the fork adds an effect and a module, adds parameters, and changes
engine behaviour. Assume anything here can change audio.

### Build fixes — unity-build-hidden includes

Vital compiles as unity builds, where translation units share one another's
includes by accident. ErraSynth compiles per-file, so each of these needs the
include it was unknowingly relying on:

| file | patch |
|---|---|
| `src/synthesis/effects/reverb.h` | `+ #include "memory.h"` (implicit inline dtor needs the complete type) |
| `src/synthesis/effects_engine/sound_engine.cpp` | `+` 4 include lines |
| `src/synthesis/synth_engine/sound_engine.cpp` | `+` 10 include lines |
| `src/synthesis/modulators/synth_lfo.cpp` | `+ #include "futils.h"` |
| `src/synthesis/modules/envelope_module.h` | `+ #include "envelope.h"` |
| `src/synthesis/modules/equalizer_module.h` | `+ #include "memory.h"` |

### JUCE 8 API migration

Vital targets JUCE 6/7; ErraSynth builds against JUCE 8.0.6 (the copy in
`serum-synth/JUCE`).

| change | files |
|---|---|
| `xxx.extensions.glX(` → `juce::gl::glX(` — JUCE 8 moved the GL entry points and `GL_*` constants into `juce::gl` | `equalizer_response.cpp`, `filter_response.cpp`, `distortion_section.cpp`, `flanger_section.cpp`, `phaser_section.cpp`, `shaders.cpp` |
| drop `override` from `getPixelScaling` / `getPixelMultiple` — gone from JUCE 8's `OpenGLRenderer` | `full_interface.h` |
| delete the 6-line `Font::getGlyphPositions` warm-up in the ctor — method removed in JUCE 8, and its results were discarded anyway | `look_and_feel/fonts.cpp` |

**Not a patch:** the remaining ~200 GL symbols (`glEnable`, `glClear`, `GL_TRIANGLES`, …)
resolve via `using namespace juce::gl;` in `Source/vital_compat/JuceHeader.h`.
Don't "fix" those in vital's sources.

### Functional changes — engine, parameters and the editor's hostability

The rest, and all of it marked with `// OpenSynth fork patch`:

| area | files | what |
|---|---|---|
| new effect | `synthesis/effects/frequency_shifter.*`, `synthesis/modules/frequency_shifter_module.*` | a whole new effect plus its module |
| new module | `synthesis/modules/user_module_rack.*` | the rack the user-module API runs in |
| parameters | `common/synth_parameters.cpp`, `common/synth_constants.h` | parameters added for the above |
| preset compatibility | `common/load_save.cpp` | version-gated migration; effect counts are literals on purpose |
| engine | `synthesis/effects/reverb.*`, `modules/reverb_module.cpp`, `modules/delay_module.cpp`, `modules/reorderable_effect_chain.cpp`, `synthesis/synth_engine/sound_engine.*`, `synthesis/effects_engine/sound_engine.cpp` | routing and engine plumbing |
| editor layout | `editor_sections/full_interface.*`, `editor_sections/synth_section.*`, `editor_sections/sample_interface.*` | pins vital's display scale so pages land on their design size, and adds the opt-in `setDesignSize()` / `fitDesignSize()` API |

Two of these are worth knowing before you touch them:

- **`editor_components/open_gl_component.cpp` is on ErraSynth's own render path.**
  It used to dereference the nearest `FullInterface` ancestor unconditionally.
  ErraSynth hosts vital's `WavetableEditSection` inside its *own* editor
  (`Source/ui/WavetableEditorOverlay.h`), where no `FullInterface` sits above the
  section, so the render anchor now falls back to
  `OpenGLContext::getTargetComponent()`. In the stock plugin that is the
  `FullInterface` itself — `full_interface.cpp` attaches the context to itself —
  so the stock path is unchanged.
- **`src/interface/**` is not inert.** Its *unmarked* hunks are the mechanical
  JUCE 8 compile fixes above and are dead code. Its marked hunks are real
  behaviour. Most only run in the vital-panel build
  (`ERRA_SYNTH_OFFICIAL_UI=ON`), but the render-anchor patch does not.

### Testing plain wavetable frame reuse on Windows

Use a fresh patched tree when switching from an older fork. An existing
`D:/vital` directory is left untouched by the setup script. Configure a Release
build with `-DVITAL_SRC=<fresh-tree>`, then run the following from the repo root.

```bash
cmake --build build --config Release --target ErraFrameProbe ErraFrameReference
python tools/frame_reuse_test.py build
```

For multi-config generators pass the directory containing the two executables
(e.g. `build/Release`) to the Python script. The reference compiles the oscillator
with `ERRA_DISABLE_PLAIN_FRAME_REUSE`. Compare every rendered byte, including
the first block, across pitch changes, spectral morphs, unison, in-place edits,
two instances, moving frames and a held fractional position. Timings are
diagnostic and vary with machine load.

The Windows JUCE FFT path can reuse an alternating output when its source bins,
blend fraction, harmonic limit and wrap boundary match exactly. The boundary
overlaps the next inverse transform's Nyquist input. The comparison uses the
actual source data so edits that preserve the table version still take effect.
Spectral morphs and records too large for the existing scratch space always
render normally and invalidate that buffer's record.

### User module automation and project recall

The rack records explicit writes to the 64 automation slots in a lock-free
mask. An unused slot at zero leaves the module's own initial value intact.
Writing zero via the host or Agent applies it on the next callback, including
when the raw value was already zero. Project snapshots also consult pending
writes before that callback. Replacing the rack clears the previous rack's
base and modulation history while playback is suspended.

ErraSynth reserves the saved automation slot while a module file is missing.
Manual relinking must use that slot. If an older project already has a live
module there, the relink reports the conflict and keeps the missing entry.
Discarding the last claim frees the slot and disconnects orphaned modulation
routes, including bypassed ones. Existing live owners keep their routes.

A missing entry in the v1 rack can carry an optional `writtenParams` bit mask.
Bit zero means the first parameter received automation while the file was
absent. The engine settings contain the actual normalized values. This lets
recovery distinguish an explicit zero from an untouched default, both when
the file returns automatically and when the user selects it manually.
Entries without the mask retain the original nonzero fallback.

A release build needs both the `ERRA_EXPLICIT_SLOT_WRITES` header and its DSP
consumer in the patched Vital tree. Refresh the tree and reconfigure before
building. The release check verifies the source stamp and the reliability
probe exercises the actual module values before and after recall.

## `juce-errasynth.patch` — the JUCE side of the fork

Start with the `8.0.6` tag of `juce-framework/JUCE` and use the patch from
the same ErraSynth checkout. It touches three files.

| file | change |
|---|---|
| `modules/juce_audio_plugin_client/juce_audio_plugin_client_VST3.cpp` | MIDI controller mapping, zone input, preset sync and tracking host input for parameter undo |
| `modules/juce_core/text/juce_String.cpp` | `String(const char*)` decodes non-ASCII as UTF-8, not Latin-1 — without this, non-ASCII preset and sample names load as mojibake |
| `modules/juce_gui_basics/native/accessibility/juce_Accessibility_windows.cpp` | do not walk an element that has already been torn down |

The VST3 instrument observes input queue points even when JUCE suppresses
an equal-value notification. This keeps preset undo from taking a parameter
back after the host has written it. The original value filter stays in place.
Preserve the upstream line endings when applying this patch.

**This file went stale once and nobody noticed.** The copy dated 2026-11-23
predated the `juce_String.cpp` commit (`2026-12-06`), so it covered 2 of 3
files; applying it produced a tree whose non-ASCII handling differed from the
binaries that were shipped. Regenerated 2026-12-13, sha256 `9b3fd50e…`. Anything
built from a patch older than that is not the build that was released. The stale
copy is the one inside the `v0.4.0` and `v0.4.1` tags; if you rebuild either of
those tags, use this patch (from `v0.4.2` on) instead of the tag's own copy.

```bash
git clone --depth 1 --branch 8.0.6 https://github.com/juce-framework/JUCE.git JUCE
cd JUCE && git apply --check ../opensynth/patches/juce-errasynth.patch \
         && git apply ../opensynth/patches/juce-errasynth.patch
```

Regenerate with `git -C serum-synth/JUCE diff 8.0.6..HEAD`. Keep the label
prefixes (`a/modules/...`) so `git apply -p1` works from a JUCE root. Verified
by applying to a clean `8.0.6` worktree and comparing all three files
byte-for-byte with the fork — that check is the only reason to trust it, so redo
it if the patch is ever regenerated. The command that settles it, run in the
clean worktree: `git add -A && git diff --cached --stat <fork HEAD>` must print
nothing.

## Notes

- Every patch is marked in-place with a `// OpenSynth fork patch` comment, so
  `grep -r "OpenSynth fork patch" D:/vital/src` lists the touched lines.
- Regenerate this patch after editing `D:/vital`:
  `diff -u --strip-trailing-cr` each changed file against `vital-src` and
  rewrite with `a/src/...` / `b/src/...` labels (`-p1` must work from a vital root).
- Compare with `diff -rq --strip-trailing-cr` — `D:/vital` files that were
  rewritten on Windows carry CRLF while the snapshot is LF, which makes every
  line look changed to a plain `diff`.
- vital is GPLv3. ErraSynth is GPLv3, so shipping these patches is fine; a
  closed-source release of ErraSynth is not, because the engine and the editor
  are both vital code.
