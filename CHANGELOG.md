# Changelog

[当前开发进度与各版更新](docs/release-notes/README.md) · [Development changes and release notes](docs/release-notes/README.md#in-development) · [Downloads](https://github.com/Erraticer/errasynth/releases)

## Early development through v0.4.3

ErraSynth has no `0.1`, `0.2` or `0.3` release, and this file will not invent
them. `CMakeLists.txt` said `VERSION 0.4.0` in the first commit and kept saying
it for eleven weeks; the number only moved on 2026-12-11. So the history below
is cut into **phases** rather than versions.

**This repository is the development tree.** Its history is the real one — 1,977
commits from the first commit to 2026-12-16, one per change, never squashed and
never rewritten — so a hash from the tables below resolves here:
`git cat-file -t 3324c64` answers `commit`. The hashes are coordinates, not
labels: each says which change carried what, and each can be checked out.

Each release tag points at the commit whose installer is the released one, so
`git checkout v0.4.3` is the source of the 0.4.3 package rather than a later
snapshot of it. The last section of this file, *Reading this file as evidence*,
lists the checks, all of which run in this clone.

Two ground rules, because a changelog that cannot be checked is decoration:

- Every row names a commit short hash and a date. The hash says which change it
  was; the date is when it landed.
- Nothing is listed as shipped unless a release artifact exists for it.

Commit count as measured on 2026-12-16: **1,977**, spread over 2026-09 (95),
2026-10 (901), 2026-11 (819), 2026-12 (162). The total keeps moving, so treat
those as a dated measurement rather than a constant; `git rev-list --count HEAD`
is the live number.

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

## 2026-12-13 — `v0.4.2`

Tag `v0.4.2` → `da896f4` (lightweight, pointing straight at the build commit).
The first release after the repository went public on 2026-12-13; 56 commits
since `v0.4.1`.

**No sound processing changed.** The changes are in the external-agent surface:
the control port, the tooling and the preset entry points.

- **One server thread per connection.** A single loop served every connection,
  so one slow command (`analyze` / `render` / `generate`) stalled the rest. Heavy
  commands still exclude each other, but no longer block reads; cross-connection
  `get` went from ~2 s to ~30 ms. The cap is 16 clients (`kMaxClients`); an
  over-cap connection is drained and answered `TOO_MANY_CLIENTS`, and `discover`
  still sees the instance when full.
- **Token auth and a write-path allowlist.** A per-instance token is written to
  the discovery card; the first request must carry it, three failures drop the
  connection. Commands that write a named path stay inside the user's home, temp
  or content tree (refusals return `PATH_REFUSED`). `generate` endpoints from
  request arguments may only be local/intranet; public ones must be saved in
  SETTINGS first, and only `http`/`https` are accepted.
- **Ports and tools.** Port attempts went 10 → 25; the 26th instance writes a log
  instead of running without a control port. `note` duration now emits its
  `note_off` even if the client dies. CLI/MCP gained `library`, `sample`,
  `transcribe` and `export`; MCP moved to a worker queue so `tools/list` answers
  in 1 ms while `analyze` runs.
- **Preset entry.** IMPORT lists `.errasynth` again, and DEF writes a factory
  patch when no `Default.errasynth` exists instead of doing nothing.
- `17b4251` (12-13): **the JUCE patch was six weeks behind the fork** — it
  covered 2 of 3 files, missing a `juce_String.cpp` change that decodes non-ASCII
  as UTF-8. Applying it produced a tree that differed from the released binaries
  in a way that compiles silently. Regenerated and verified against a clean
  `8.0.6` worktree — empty diff. Restores the GPLv3 §6 claim that the source
  archive can reproduce the shipped binaries.

Artifacts: `ErraSynth_Setup_v0.4.2_da896f4.exe` (38,516,421 B, sha256
`9e5f24a83a9a73ca…`), `ErraSynth_FX_Setup_v0.4.2_da896f4.exe` (24,555,761 B,
sha256 `184a2d377455562e…`), plus both source archives. Full notes:
`docs/release-notes/v0.4.2.md`.

## 2026-12-16 — `v0.4.3`

Tag `v0.4.3` → `36d236b` (lightweight, pointing straight at the build commit).
16 commits since `v0.4.2`.

**No sound processing changed.** A live audio `listen` loop for external agents,
plus a batch of cursor and hover fixes.

- **`listen` pushes the final output.** On the same connection, PCM (s16le/f32le,
  base64, 20 Hz default, 60 Hz max) until `seconds` runs out and `audio_end`
  arrives. `AudioTap` is a lock-free ring buffer beside REC in the same
  `processBlock`; the audio thread does not allocate or lock. Clients:
  `listen()` / `listen_to_wav()`, CLI `listen --out`, MCP `listen`.
- **Hearing gate.** The MCP tool is only registered when `ERRASYNTH_HEARING=1`;
  otherwise a call returns `LISTEN_DISABLED`. `watch` also gets its missing
  token back.
- **Cursor and hover feedback matches the gesture** (UX-003, UX-004): FxMixBar /
  AmountBar hover faces, modulation bars and compact readout bars show the axis
  they actually drag, and `publishRings` coordinates are corrected at 0.75 scale.

Artifacts: `ErraSynth_Setup_v0.4.3_36d236b.exe` (38,545,812 B, sha256
`c980bbf48e96c102…`), `ErraSynth_FX_Setup_v0.4.3_36d236b.exe` (24,564,545 B,
sha256 `94277043bd44e0e2…`), plus both source archives. Full notes:
`docs/release-notes/v0.4.3.md`.

---

## Reading this file as evidence

If you are here to judge whether the project is active rather than to read
release notes, these are the checks that do not require trusting prose — each
one was run in a fresh clone of this repository before being written down.

| claim | how to check |
|---|---|
| this is the real history, not a mirror | `git log --reverse \| head -1` → `Initial commit: OpenSynth`, 2026-09-24; no subject in the log begins with `sync:` |
| every release exists, and each tag agrees with its own version | `git tag -l` → nine tags, four of them releases (`v0.4.0` … `v0.4.3`); `git show v0.4.3:CMakeLists.txt \| grep ^project` → `project(ErraSynth VERSION 0.4.3)` |
| 0.4.1 changed no DSP | `git diff --name-only v0.4.0..v0.4.1 -- Source/` → 3 files: the control server's introspection and the updater; `git diff --name-only 0ee938d..66f8017` → 5 files, none of them source |
| the vital patch is the size this file says | `grep -c '^--- a/' patches/vital-errasynth.patch` → 74 modified, plus 8 created (`^--- /dev/null`) |
| the binaries are the ones described | `sha256sum` on the asset you downloaded, against the digest on the Release page |
| the license is not aspirational | `LICENSE`, `NOTICE.md`, and `licences/` inside the installer |

The release tags are cut at the commits the installers were built from:
`v0.4.0` → `08dc7b2` (2026-12-08 23:37), `v0.4.2` → `da896f4` (2026-12-13
23:06), `v0.4.3` → `36d236b` (2026-12-16 00:27). `v0.4.0` and `v0.4.1` are
annotated tags; `v0.4.2` and `v0.4.3` are lightweight tags that point straight at
their build commits (`git cat-file -t v0.4.3` → `commit`). The one tag that sits
past its build commit is `v0.4.1` → `66f8017`, six commits after `0ee938d`, the
tree the binary was compiled from — five files in all: the two `.iss` scripts,
`pack-release.sh`, the acceptance script and one document, nothing that compiles.
So a tag here answers "what exactly went into those binaries", which is a
stronger claim than "what the tree looked like that day". The dates in the phase
headings come from the release record.

The history rows above are checkable in a fresh clone, with no outside
repository. The last three need the release assets and the installer, which is
what they are for. Where a number was measured on a particular day it says so,
because the counts keep moving.
