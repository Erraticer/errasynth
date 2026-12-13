# NOTICE — third-party components

ErraSynth's own source code is licensed under the **GNU General Public License,
version 3** (`LICENSE`). This file lists everything else that ends up inside the
built plugin or is shipped alongside it, and where each licence text lives.

If you are redistributing a build, ship `LICENSE` and this file with it. The
release packages made by `pack-release.sh` already do that (they carry a
`licences/` folder with all of the texts below).

---

## 1. The synthesis engine — vital

| | |
|---|---|
| Component | Fork of [vital](https://github.com/mtytel/vital) (Matt Tytel) |
| Licence | **GPLv3** |
| Form in this repo | The fork is distributed as a patch, `patches/vital-errasynth.patch`, applied to a pristine vital checkout — see `scripts/setup-vital.sh`. The engine sources are therefore built from upstream vital plus that patch, both GPLv3. |

vital's own README asks for four things of forks. ErraSynth complies with all
four: it does not use the name "vital" or its logo in the product, it does not
redistribute vital's presets or wavetables (there are none in this repo), it
does not connect to vital.audio's account services, and it is not an iOS build.

## 2. Application framework — JUCE

| | |
|---|---|
| Component | JUCE **8.0.6** |
| Licence | **AGPLv3**, or a commercial JUCE licence |
| Text | `LICENSE-AGPL-3.0.txt` (repo root, **the full text**), `../JUCE/LICENSE.md` (JUCE's own summary, in the source tree), `licences/AGPL-3.0.txt` and `licences/JUCE-AGPLv3.md` (in a release) |

JUCE 8 changed from the GPLv3 (JUCE 7) to the **AGPLv3**. Because this project
links JUCE's AGPLv3 code with GPLv3 code, GPLv3 §13 applies to the combined
work: **anyone who offers ErraSynth to users over a network must offer those
users the source code.** Running the plugin or the standalone locally does not
trigger this. Building from source with a commercial JUCE licence instead of the
AGPLv3 removes the obligation.

**Why the root `LICENSE` is GPLv3 but this directory also carries AGPLv3.** Both
texts apply to different halves of the same bundle, so both have to travel with
it. Everything written for this project is GPLv3 (`LICENSE`); the JUCE code it
links is AGPLv3, and a distribution that combines them has to honour AGPLv3 §13
on top of GPLv3. Shipping only the GPLv3 text would leave a recipient holding a
binary they cannot fully place. `LICENSE-AGPL-3.0.txt` is the verbatim licence
text as published by SPDX (`AGPL-3.0-only`); the canonical copy is
<https://www.gnu.org/licenses/agpl-3.0.txt>.

`JUCE/LICENSE.md` also lists JUCE's 18 bundled dependencies with their licences;
it is copied into release packages unchanged rather than summarised here.

## 3. Bundled libraries

| Component | Licence | Text |
|---|---|---|
| **zstd** (decompressor only) | Simplified BSD | `Source/third_party/zstd/LICENSE`, `.../ZSTD_LICENSE` |
| **wasmtime 49.0.1** (C API, linked statically) | Apache-2.0 WITH LLVM-exception | `third_party/wasmtime/LICENSE` |
| **ONNX Runtime 1.x** (C API, `onnxruntime.dll` loaded at run time) | MIT | `third_party/onnxruntime/LICENSE` |
| **Spotify Basic Pitch** — `resources/models/basic_pitch.onnx` | Apache-2.0 (code and weights) | `licences/Apache-2.0.txt`; provenance and checksum in `resources/models/README.md` |
| **Microsoft Visual C++ Runtime** (3 DLLs, shipped beside each binary) | Microsoft Visual Studio licence terms (redistributable) | — |

### The TRANSCRIBE page's engine

`resources/models/basic_pitch.onnx` (226 KB) is the one file
`Source/Transcribe/` loads, through `onnxruntime.dll`. Neither is compiled in;
both are copied beside each format's binary by the build, and `pack-release.sh`
carries them into the package's `models/` folder next to `ErraSynth.exe` or
inside the `.vst3` bundle. A build that lacks them still installs and runs — the
TRANSCRIBE tab reports "engine unavailable" and nothing else changes.

`basic_pitch.onnx` is **Apache-2.0**, code *and* weights: it is `nmp.onnx` from
`spotify/basic-pitch` (`basic_pitch/saved_models/icassp_2022/`), the tf2onnx
1.15.1 / opset 15 export, unmodified — no conversion, no quantization.
Basic Pitch is Bittner et al., *"A Lightweight Instrument-Agnostic Model for
Polyphonic Note Transcription and Multipitch Estimation"* (ICASSP 2022). The
file is gitignored rather than committed; `resources/models/README.md` records
the upstream path, the size, the sha256 and the measured graph I/O.

**Nothing from the retired MATCH engine ships any more.** `crepe_model.onnx`
(85 MB, MIT) and `wtsv2_tail.onnx` (17 KB, Apache-2.0, derived from Syntheon's
`WTSv2` checkpoint) were its two models; MATCH was torn down on 2026-10-24 (tag
`match-final-20261024`, archive `D:/errasynth-archive/match-feature-20261024`)
and those files are no longer built, packed or installed. If a release folder
from before that date is opened, expect them there.

wasmtime's static library is not committed (`.gitignore` excludes `*.lib`); see
`third_party/wasmtime/README.md` for the exact upstream release and how to fetch
it.

### The MATCH page's preset template (removed with MATCH)

Until 2026-10-24 this tree also carried `resources/syntheon/init.vital`
(252,889 B) — the empty-preset document the native Syntheon engine started from —
and `Source/SynthMatch/PresetWriter.h`, which copied it and overwrote seven values
before writing a preset. Both went out with the retired MATCH engine (tag
`match-final-20261024`): neither `resources/syntheon/` nor `Source/SynthMatch/`
exists in this tree any more, and no current build reads them.

That file originated from Vital Audio's own `init.vital`, shipped inside the
synthesizer this project forks, and was redistributed on the same terms as the
rest of that tree — default values only, no sampled or recorded content. It is
named here because §1 says this repository redistributes no vital presets or
wavetables: that holds for the tree as it stands, and this was the single file
that ever made it not quite true. It is still in the history, in the commits
before MATCH was torn down, which is where an old tag that predates this removal
will show it.

The MSVC runtime is the one component here that is **not** compiled in. The
binaries link the CRT dynamically, so they import `MSVCP140.dll`,
`VCRUNTIME140.dll` and `VCRUNTIME140_1.dll`. A release carries those three beside
each binary — in all three format folders — so the package runs on a machine that
has never had a Visual C++ redistributable installed. Without them the plugin
fails to load and the host reports nothing that points at the cause, which is why
they are shipped rather than left to the user to obtain.

They are copied from Visual Studio's own `VC/Redist/MSVC/<ver>/x64/
Microsoft.VC143.CRT` folder by `pack-release.sh`, which refuses to pack without
it — not from `System32`, whose copies arrived with whatever other installer last
put them there and carry no licence to pass on.

Redistribution is permitted by the Visual Studio licence terms: the DLLs may
travel with an application built using Visual Studio and may not be distributed
or sold on their own. They ship unmodified, beside the binaries that need them,
and are not offered separately — which is what those terms describe. No separate
licence text has to accompany them.

## 4. Fonts

The interface fonts are **not** covered by ErraSynth's GPLv3 grant; each stays
under its own licence, and every licence requires the text to travel with the
font — including when the font is embedded in a binary, which is the case here
(they are compiled in through `juce_add_binary_data`).

| File | Family | Licence | Text |
|---|---|---|---|
| `MiSansLatin-Regular.ttf`, `MiSansLatin-Heavy.ttf` | MiSans Latin v4.007, © 2020–2024 Beijing Xiaomi Mobile Software Co.,Ltd. | **Xiaomi's own terms** — free for commercial use; embedding allowed **provided the software names MiSans**. Not OFL. | `resources/fonts/MiSans-LICENSE.txt` |
| `Lato-Regular.ttf`, `Lato-Bold.ttf` | Lato (Reserved Font Name "Lato"), © tyPoland Łukasz Dziedzic | **SIL OFL 1.1** | `resources/fonts/OFL.txt` |
| `DroidSansMono.ttf` | Droid Sans Mono Regular | **Apache License 2.0** | `resources/fonts/Apache-2.0.txt` |
| `Lato-Light.ttf` | Lato Light | **SIL OFL 1.1** | `resources/fonts/OFL.txt` |
| `Montserrat-Light.otf`, `Montserrat-Regular.ttf` | Montserrat | **SIL OFL 1.1** | `resources/fonts/OFL.txt` |

**The attribution MiSans asks for** is carried in four places: the `typeface` and
`font credit` lines of the diagnostics summary the plugin itself writes
(`Source/ui/Diagnostics.h`), this file, the `MiSans-LICENSE.txt` copied into
every release's `licences/`, and the installer's licence page
(`installer/LICENCE-NOTICE.txt` and its `.zh-CN` twin), which names MiSans Latin
by version and copyright holder before anything is installed. The two summary
lines name whichever family is in force — a report that credited MiSans while
drawing Lato would be the one wrong statement in a file whose job is to be
accurate. The fonts are embedded only — no release package contains a loose font
file.

**Two of these families are selectable; four are not.** The interface draws in
`misans` (default) or `lato`, chosen per skin by `style.font` — see
`docs/SKIN_FORMAT.md` §3.3 and `Source/ui/UiFont.h`. `Lato-Light`,
`DroidSansMono` and both Montserrat faces are compiled in but referenced by
nothing. They are kept because removing them is a packaging decision, not a code
one.

Copyright notices, per-font licence strings, md5s and the measured properties
the code relies on are recorded in `resources/fonts/README.md`.

## 5. Preset-import parameter tables

`Source/SerumTables.h` carries the Serum parameter names used by the preset
importer. Those tables were **transplanted from the serum2vital project (GPLv3,
Ben Tesser)** — they are not extracted from Xfer's binaries. See the header
comment in that file.

## 6. The assistant's knowledge documents

`Source/ai/prompts/` and `Source/ai/skills/` are compiled into the plugin and
read by the assistant at run time: the persona, the parameter references, and the
how-tos that tell it how to build a sound and write a part. They are this
project's own writing and are covered by its GPLv3 grant like the rest of the
source.

One of them, `skills/howto/write_a_melody.md`, had its **structure** informed by
[`jeffreytse/grimoire-core`](https://github.com/jeffreytse/grimoire-core),
`skills/music/theory/write-melody`, which is MIT: *Copyright (c) 2026 Jeffrey
Tse*. No text from it is reproduced. What came across is the order of the ideas -
a motif of a few notes, exact repetition before development, one climax in the
last third, a phrase that asks and then answers - all of which is general
practice, and all of which is re-stated here in this plugin's own terms (steps,
`pattern_set`, one pattern per layer). `write_a_chord_part.md` and the rest are
written from general theory and contain nothing from that document at all.

The set that tells it how to write a part - `write_a_bassline.md`,
`write_a_beat.md` and `write_an_arp.md`, routed from
`write_for_this_patch.md` - owes its **shape** to
[`jeremyruppel/claude-collider`](https://github.com/jeremyruppel/claude-collider),
`.claude/skills/songwriting/`, which is MIT: *Copyright (c) 2025 Jeremy Ruppel*.
What came across is the division of the subject by *part* rather than by
instrument, and three principles that are general practice anyway: keep each part
in its own register, give one part the steady rhythm so another can syncopate it,
and repeat once before you vary. No text is reproduced, and the numbers here are
not theirs - they are this engine's: steps and ticks, `pattern_set`'s four
fields, the `swing` scale from 0 to half a step, and a measured velocity that is
a modulation source rather than a volume.

Where a number is a convention rather than a rule - a note held for roughly half
to ninety percent of its slot, a staccato near a third - it is recorded because
it is checkable against the grid, not because it was quoted from anywhere.

Deliberately, nothing in this directory is taken from CC-BY-SA or share-alike
material (Wikipedia, Open Music Theory and the like), and no exercise, example or
example melody from any published method book is copied. Rules and facts are not
protected by copyright and wording is, so the safest route and the one taken here
is: read for the ideas, write the words ourselves.

## 7. Trademarks

- **vital** is a project by Matt Tytel. ErraSynth is a fork of it and is not
  affiliated with or endorsed by its author.
- **Serum** is a trademark of **Xfer Records**. ErraSynth is not affiliated with,
  endorsed by, or sponsored by Xfer Records. Its preset importer reads the file
  formats those products write, in order to interoperate with them.
- **JUCE** is a trademark of Raw Material Software Limited.

## 8. Not in this repository

- **VST2 SDK headers.** Steinberg's licence forbids redistributing them, so they
  are not committed; a VST2 build needs the user to supply them (see `README.md`).
- **VST3 SDK** is vendored inside JUCE, under the GPLv3 / Steinberg proprietary
  dual licence.
