# Changelog

[各版更新与原包](docs/release-notes/README.md) · [Published versions](docs/release-notes/README.md#published-versions) · [早期开发记录 / Development history](docs/release-notes/development.md) · [Downloads](https://github.com/Erraticer/errasynth/releases)

## 2027-01-01 · ErraSynth 0.4.31 · Windows x64

[中文更新详情](https://errasynth.pages.dev/zh/changelog/#v0.4.31) · [Release notes](https://errasynth.pages.dev/changelog/#v0.4.31) · [GitHub](https://github.com/Erraticer/errasynth/releases/tag/v0.4.31)

Windows 乐器与 FX 正式包更新 Agent Bridge 1.15.2、安装器原位升级和 ZIP 下载，Sessions 保持 1,616 个预设及内嵌 MIDI。

Windows instrument and FX packages update Agent Bridge 1.15.2, in-place installer upgrades and ZIP downloads. Sessions keeps 1,616 presets with embedded MIDI.

## 2027-01-01 · ErraSynth 0.4.31 · macOS · Beta 1

[中文更新详情](https://errasynth.pages.dev/zh/changelog/#v0.4.31-macos-beta.1) · [Release notes](https://errasynth.pages.dev/changelog/#v0.4.31-macos-beta.1) · [GitHub](https://github.com/Erraticer/errasynth/releases/tag/v0.4.31-macos-beta.1)

Intel 与 Apple Silicon 分包，含乐器、FX、VST3、AU 和本机 Bridge。

Separate Intel and Apple Silicon packages include the instrument, FX, VST3, AU and local Bridge.

## 2027-01-01 · ErraSynth 0.4.31 · Ubuntu 24.04 x86_64 · Linux Pilot 1

[中文更新详情](https://errasynth.pages.dev/zh/changelog/#v0.4.31-linux-pilot.1) · [Release notes](https://errasynth.pages.dev/changelog/#v0.4.31-linux-pilot.1) · [GitHub](https://github.com/Erraticer/errasynth/releases/tag/v0.4.31-linux-pilot.1)

Linux 乐器实验包含 Bridge 1.15.2，带库版含 1,616 个预设。真实硬件与其他桌面环境仍需独立验证。

The Linux instrument pilot includes Bridge 1.15.2. The full package includes 1,616 presets. Real hardware and other desktop environments still need separate validation.

## 2027-01-01 · ErraSynth 0.4.30 · Ubuntu 24.04 x86_64 · Linux Pilot 1

[中文更新详情](https://errasynth.pages.dev/zh/changelog/#v0.4.30-linux-pilot.1) · [Release notes](https://errasynth.pages.dev/changelog/#v0.4.30-linux-pilot.1) · [GitHub](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-linux-pilot.1)

Ubuntu 24.04 x86_64 乐器实验版。完整版含 1,616 个预设，已有音色库可只下程序。两个包都含 Bridge 1.15.2。

Instrument pilot for Ubuntu 24.04 x86_64. Get the full package with 1,616 presets or the smaller download if you already have the library. Both include Bridge 1.15.2.

## 2027-01-01 · ErraSynth 0.4.30 · macOS · Beta 1

[中文更新详情](https://errasynth.pages.dev/zh/changelog/#v0.4.30-macos-beta.1) · [Release notes](https://errasynth.pages.dev/changelog/#v0.4.30-macos-beta.1) · [GitHub](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-macos-beta.1)

macOS 13 起可用。Intel Mac 和 Apple Silicon 分包下载，乐器与 FX 均含独立版、VST3 和 AU。

For macOS 13 and later, Intel and Apple Silicon Macs have separate downloads. Each includes the synth and FX in standalone, VST3 and AU formats.

## 2027-01-01 · ErraSynth 0.4.30

[中文更新详情](https://errasynth.pages.dev/zh/changelog/#v0.4.30) · [Release notes](https://errasynth.pages.dev/changelog/#v0.4.30) · [Windows x64 and Sessions](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30)

Windows 乐器新增「检查并复制」，可把当前实例的连接提示交给外部 Agent。更新时会打开对应的乐器或 FX 下载区。 乐器安装器包含 Agent Bridge 1.15.2。重开工程后请重新复制，先让助手读回音色名。Sessions 沿用原有 1,616 个音色。

CHECK & COPY verifies the current Windows instrument instance before copying a prompt for an external Agent. Update links now open the matching synth or FX download. The instrument installer includes Agent Bridge 1.15.2. Copy again after reopening a project and ask the assistant to read back the preset name. Sessions retains the same 1,616 presets.

## 2027-01-01 · ErraSynth 0.4.29

[中文更新详情](https://errasynth.pages.dev/zh/changelog/#v0.4.29) · [Release notes](https://errasynth.pages.dev/changelog/#v0.4.29) · [Windows x64 and Sessions](https://github.com/Erraticer/errasynth/releases/tag/v0.4.29)

修复 FX 切换过采样后重开工程声音可能改变的问题。SAVE 会按所选格式补全扩展名，乐器和 FX 可分别升级。 Windows 乐器安装器自带 Agent Bridge 1.15.1。Sessions 沿用原有的 1,616 个音色。感谢 [willren5](https://github.com/Erraticer/errasynth/pull/11) 的六项贡献（#6–#11）。

Fixed a change in FX sound after adjusting oversampling and reopening a project. SAVE adds the chosen file extension. The instrument and FX can be upgraded separately. The Windows instrument installer includes Agent Bridge 1.15.1. Sessions retains the same 1,616 presets. Thanks to [willren5](https://github.com/Erraticer/errasynth/pull/11) for six contributions (#6–#11).

## 2026-12-30 · ErraSynth 0.4.28

[中文更新详情](https://errasynth.pages.dev/zh/changelog/#v0.4.28) · [Release notes](https://errasynth.pages.dev/changelog/#v0.4.28) · [Windows x64 and Sessions](https://github.com/Erraticer/errasynth/releases/tag/v0.4.28)

用 DEMO 或 PROJECT 试听 AI 调整，再决定是否应用。Sessions 音色库也可单独下载。 Windows 乐器与 FX 同步更新。macOS 和 Linux 仍使用各自的实验版。

Hear proposed edits on a DEMO or your PROJECT phrase before applying them. The Sessions library is also available separately. Windows instrument and FX builds are updated. The macOS and Linux applications remain on their existing experimental releases.

## Early development through v0.4.3

The root commit `3324c64` already sets `VERSION 0.4.0` in `CMakeLists.txt`.
Development began on September 24, 2026. The first public Windows release followed on December 8.
No public tags or packages for versions 0.1 through 0.3 were found.

These historical tables use UTC+08:00. The [bilingual archive](docs/release-notes/README.md) uses UTC.
At `8747123` on December 16, `git rev-list --count 8747123` reports 1,977 commits including merges.
September accounts for 95, October for 901, November for 819 and December through that commit for 162.
The short IDs in the tables identify the changes. For example, `git show 3324c64` opens the first commit.

---

## 2026-09-24 → 2026-09-30 — an editor over somebody else's engine

The first week of work comprises 95 commits.

| date | commit | what |
|---|---|---|
| 09-24 | `3324c64` | Initial commit, as **OpenSynth**. The vital fork patch comes in with it, not later. |
| 09-24 | `61d45b1` | First editor pass: every one of the engine's parameters gets a control. |
| 09-25 | `a894ee8` | Load the wavetables a preset only names — the import path is not a table dump. |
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

October accounts for 739 non-merge commits. A Windows installer lets musicians run
the instrument outside the build folder.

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
| 10-22 | `7c9d97e` | The designer now checks whether controls on nested pages can receive clicks. |
| 10-23 | `a3605b5` | Wavetables get their own `.errawt` envelope; `.vitaltable` and `.wav` still read. |
| 10-24 | `96fab97` | Hold the waveform to audition the dry signal. |
| 10-24 | `332125a` | **TRANSCRIBE replaces MATCH** in the editor. |
| 10-24 | `20dd667` | Connect the transcription engine to file drop, selection, audition and note entry. |
| 10-28 | `c51ee77` | Slice a recording at transients and map the slices to keys. |
| 10-30 | `9e67d8e` | SAMPLE right-click and REC save-as; the name and folder go to the user. |

## 2026-11 — the effects stop looking like knobs

November accounts for 513 non-merge commits, including changes to the ten
effects and their on-screen controls.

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

[Release files](https://github.com/Erraticer/errasynth/releases/tag/v0.4.0) include `ErraSynth_Setup_v0.4.0_08dc7b2.exe` (38,489,200 bytes) and
`ErraSynth_FX_Setup_v0.4.0_08dc7b2.exe` (24,515,517 bytes). See the [full notes](docs/release-notes/v0.4.0.md).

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
sha256 `2527a9db06856975…`), plus the project and Vital source archives.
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

The checks below refer to the early Windows releases. The last two also require the original packages.

| claim | how to check |
|---|---|
| First commit | `git log --max-parents=0 --format="%h %s" HEAD` → `3324c64 Initial commit: OpenSynth` |
| First four release tags | `git tag --list v0.4.0 v0.4.1 v0.4.2 v0.4.3`. Inspect each tagged tree with `git show v0.4.3:CMakeLists.txt` or the matching tag. |
| 0.4.1 changed no DSP | `git diff --name-only v0.4.0..v0.4.1 -- Source/` → 3 files: the control server's introspection and the updater; `git diff --name-only 0ee938d..66f8017` → 5 files, none of them source |
| Vital patch at the v0.4.3 build | `git show 36d236b:patches/vital-errasynth.patch \| grep -c '^--- a/'` reports 74 modified files. Use `^--- /dev/null` to count the 8 additions. |
| the binaries are the ones described | `sha256sum` on the asset you downloaded, against the digest on the Release page |
| the license is not aspirational | `LICENSE`, `NOTICE.md`, and `licences/` inside the installer |

The first four Windows tags identify the release trees. The program revisions for
0.4.0, 0.4.2 and 0.4.3 are `08dc7b2`, `da896f4` and `36d236b` respectively. The tag that sits
past its build commit is `v0.4.1` → `66f8017`, six commits after `0ee938d`, the
tree the binary was compiled from — five files in all: the two `.iss` scripts,
`pack-release.sh`, the acceptance script and one document, nothing that compiles.
The binary revision is recorded separately from the release tag in the [release archive](docs/release-notes/README.md).
For a file-level comparison, use the original release attachments and their SHA-256 digests.
