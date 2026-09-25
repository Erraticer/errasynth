# Fork patches for vital

ErraSynth compiles [vital](https://github.com/mtytel/vital) (GPLv3, © Matt Tytel)
as its synthesis engine and, since 2026-09-24, also as its editor UI.

Vital is **not vendored** into this repo. CMake compiles a pre-built copy that
sits outside it:

```cmake
# CMakeLists.txt:12
set(VITAL_SRC "D:/vital")
```

That outside copy is an unmodified vital snapshot plus the 14 patches in
`vital-errasynth.patch`. Before this file existed, those patches lived *only*
inside `D:/vital` — deleting it, reinstalling Windows or moving to another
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

## What the 14 patches do

Two groups, no functional changes — the engine's audio behaviour is untouched.

### Build fixes (6 files) — unity-build-hidden includes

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

### JUCE 8 API migration (8 files)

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
