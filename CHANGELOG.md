# Changelog

ErraSynth has no `0.1`, `0.2` or `0.3` release, and this file will not invent
them. `CMakeLists.txt` said `VERSION 0.4.0` in the first commit and kept saying
it for eleven weeks; the number only moved on 2026-12-11. So the history below
is cut into **phases**, and every phase is anchored to a tag or a commit you can
check out and read for yourself.

Two grounds rules, because a changelog that cannot be verified is decoration:

- Every row names a commit short hash and a date. `git show <hash>` is the proof.
- Nothing is listed as shipped unless a release artifact exists for it.

Commit count as of `17b4251` (2026-12-13): **1911**, spread over 2026-09 (95),
2026-10 (901), 2026-11 (819), 2026-12 (96).

---

## 2026-09-24 → 2026-09-30 — an editor over somebody else's engine

The first nine days: 95 commits, and the product shape is already visible.

| date | commit | what |
|---|---|---|
| 09-24 | `3324c64` | Initial commit, as **OpenSynth**. The vital fork patch comes in with it, not later. |
| 09-24 | `61d45b1` | First editor pass: every one of the engine's parameters gets a control. |
| 09-24 | `a894ee8` | Load the wavetables a preset only names — the import path is not a table dump. |
| 09-25 | `1221fc1` | **Rename to ErraSynth**, one day in. |
| 09-25 | `a48f467` | The AI page: a chat that can drive the synth. |
| 09-25 | `2a7565a` | Bode frequency shifter, the tenth effect. |
| 09-25 | `d296344` | Offline analyzer, so a converted preset can be *measured* instead of guessed at. |
| 09-26 | `4a6e687` | FX page rebuilt as a pedalboard with faces and a slot trace. |
| 09-27 | `f8c1971` | FILTER 1 and 2 merged into one column with a tab strip. |
| 09-28 | `d7957b1` | Control server learns Seed-Audio's dialect, not only OpenAI's. |
| 09-29 | `1d1419d` | **LICENSE (GPLv3) lands**, together with tag `baseline-20260929`. |
| 09-30 | `1955b20` | vital patch: cap the filter column, fix modulation band columns. |

Why GPLv3 from day six: the binary links keyed vital code, so the license is a
consequence, not a choice. See `NOTICE.md`.

## 2026-10 — it becomes a product instead of a program

719 non-merge commits this month. The instrument stops being something you run
from a build folder.

| date | commit | what |
|---|---|---|
| 10-01 | `2fe9f51` | SAMPLE splits out of OSC into its own tab. |
| 10-04 | `92a0bd0` | License texts and a source pointer ship **inside the package** (open-source compliance P0). |
| 10-06 | `a34439a` | **First Windows installer**; VST3 shipped as a bundle, not a loose dll. |
| 10-07 | `49124bd` | MASCOT: a frameless pet window that moves on the host's beat. |
| 10-07 | `b69fec8` | MODULES card grid, 4×2 plus a texture slot. |
| 10-08 | `5773248` | Product site scaffold (landing page, bilingual, light variant). |
| 10-14 | `17a0ab5` | SETTINGS gains DIAGNOSTICS: one click exports a bundle, and the binary reports its own build commit. |
| 10-15 | `9050a2e` | **Piano roll**: internal sequencer plays in time with the host, and exports `.mid`. |
| 10-17 | `7c9d97e` | Designer hit-testing rewritten — coverage of clickable areas 4–35% → 90–100%. |
| 10-23 | `a3605b5` | Wavetables get their own `.errawt` envelope; `.vitaltable` and `.wav` still read. |
| 10-24 | `96fab97` | **TRANSCRIBE replaces MATCH**; tag `match-final-20261024` marks the last build before the swap. |
| 10-28 | `c51ee77` | **SLICE_TO_KIT**: one recording becomes a one-shot kit, batch retune plus transient slicing. |
| 10-30 | `9e67d8e` | SAMPLE right-click and REC save-as; the name and folder go to the user. |

## 2026-11 — the effects stop looking like knobs

512 non-merge commits, almost all of them about making ten effects legible
without a manual.

| date | commit | what |
|---|---|---|
| 11-01 | `9e4a78a` | Presets are searchable by name (paging is not searching). |
| 11-02 | `dd56ea4` | AI DEEP THINKING switch, going through `/v1/responses` so reasoning and tool calls can overlap. |
| 11-09 | `6848a4d` | Dropdowns unified: fixed 22 px rows, one entry point, popups sized by content. |
| 11-13 | `e7b5883` | FX visualization audit: subject, coverage, size and gestures for all ten graphs. |
| 11-16 | `aa47412` | `lofi_tape` hiss becomes adjustable and is band-limited to 7 kHz. |
| 11-18 | `5530f47` | DIST's filter moves from a bottom strip into the picture itself. |
| 11-19 | `81332b7` | REV's right half becomes a timbre response (pre band-pass plus two shelves) instead of a decay curve. |
| 11-20 | `fac8581` | FLAN phase ruler, OFFSET draggable. |
| 11-21 | `db33f94` | DELAY's two FREQ knobs gated by their own sync state — they did nothing at the factory tempo. |
| 11-23 | `c75be22` | Site copy cut down: no more explaining the design, no more em-dash sentences. |

## 2026-12-08 — `v0.4.0`

First release where the synth **and** the FX product go out from the same build.
Tag `v0.4.0` → `08dc7b2`.

What was actually broken and got fixed:

- **FX modulation had never run.** Every modulation processor was attached to
  per-note routing; an effect has no notes, so nothing was ever processed. LFO
  read `0` Hz, connections sat silent. Moved to global routing: `8.000000 Hz`,
  swing `0.9651`, connection output `-28.97 .. 28.94`.
- **Voice pool leaked.** `noteOff` never returned a voice; after 70 notes 34
  voices stayed resident. Return is now keyed on the envelopes going silent, not
  a timer (a timer would cut the release the user configured). Back to 0 voices
  within 39 silent blocks.
- ENV turned out to be note-triggered and therefore dead on a pure audio track.
  The interface now says so on the curve and in the tooltip instead of looking
  broken.

Artifacts: `ErraSynth_Setup_v0.4.0.exe` (38.5 MB), `ErraSynth_FX_Setup_v0.4.0.exe`
(24.5 MB). Full notes: `docs/release-notes/v0.4.0.md`.

## 2026-12-12 — `v0.4.1`

**Not one line of DSP changed.** Diffs between `0ee938d` and `66f8017` touch
`installer/*.iss`, `pack-release.sh`, `scripts/_acceptance.py` and docs only, so
the binaries are byte-identical to `0ee938d`. The tag sits on `66f8017` because
that is where the outer shell matches the payload.

- **The installer looks before it writes.** Held-file detection is a write
  attempt with `share=0`, and only error 32/33 counts as held; 5
  (`ACCESS_DENIED`, i.e. a read-only file) must not block an install. The first
  version used a read-open test and flagged read-only files as in use.
- **When something is held, it names the program** — `ErraSynth.exe (PID 26444)`
  — and refuses, rather than telling the user to "close the program".
- **When a host merely has the plugin loaded, it asks instead of refusing.**
  Measurement disproved the assumption behind the first design: a mapped plugin
  dll does not block writes; only the product's own `.exe` does. So the real
  consequence is "installs but does not take effect until the host restarts",
  which is a question, not a veto.
- The prompt moved to `ReadyLabel2a/b`; `WelcomeLabel2` was dead code on a
  license-first wizard.
- The installer reports the VST2 path it wrote to, since that directory is the
  one users cannot find.

Artifacts: `ErraSynth_Setup_v0.4.1_0ee938d.exe` (38,502,021 B, sha256
`884778393a9ced5a…`), `ErraSynth_FX_Setup_v0.4.1_0ee938d.exe` (24,528,914 B,
sha256 `2527a9db06856975…`), plus the corresponding vital source archive.
Full notes: `docs/release-notes/v0.4.1.md`.

## Unreleased since `v0.4.1`

| date | commit | what |
|---|---|---|
| 12-13 | `17b4251` | **The JUCE patch was six weeks behind the fork.** It covered 2 of 3 files, missing a `juce_String.cpp` change that decodes non-ASCII as UTF-8. Applying it produced a tree that differed from the released binaries in a way that compiles silently. Regenerated; verified by applying to a clean `8.0.6` worktree and diffing against the fork — empty. This also restores the GPLv3 §6 claim that the source archive can reproduce the shipped binaries. |

---

## Reading this file as evidence

If you are here to judge whether the project is active rather than to read
release notes, these are the checks that do not require trusting prose:

| claim | how to check |
|---|---|
| kept moving through the period | `git log --format=%ad --date=short \| cut -c1-7 \| sort \| uniq -c` |
| the two release tags are real | `git rev-parse v0.4.0^{commit} v0.4.1^{commit}` → `08dc7b2`, `66f8017` (both tags are annotated, so the bare name resolves to the tag object, not the commit) |
| 0.4.1 changed no DSP | `git diff --stat 0ee938d..66f8017` |
| the source archive reproduces the binaries | `patches/README.md`, the JUCE patch section |
| the license is not aspirational | `LICENSE`, `NOTICE.md`, `licences/` in the shipped package |
