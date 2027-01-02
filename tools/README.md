# ErraSynth external control

## Windows Agent Bridge

Optional setup task registers the ErraSynth skill in ~/.agents/skills/errasynth for the current user.
In PowerShell from the installation directory run .\AgentBridge\ErraSynthBridge.exe --skill status
or replace status with install or remove. Unchecking on upgrade leaves the previous skill in place.
Remove it from the original account before uninstalling under another account. Modified and
unmanaged skills are preserved. Restart the host if necessary. Skill selection depends on the host.
The skill uses --discover for read-only instance discovery. No PATH or MCP edits are required.

Choose AI > Chat in ErraSynth to configure an API connection. For an external
desktop agent choose AI > External Agent > Copy Prompt and paste it along with
your request. The command starts read-only, scoped to this running instance.
It needs local command execution. Recopy after the plugin restarts. Session
mode uses the sound tools without live recording. For a test, stage the
AgentBridge folder next to ErraAgentProbe.exe and run
python tools/agent_handoff_test.py PATH_TO_PROBE.

For a local check, use TEST CONNECTION in the intended plug-in. Append
`--help` to its freshly copied `--session PORT ID` command for identity and
tools only. To list local instances, replace the session arguments with
`--discover` and keep the executable path from that installation.
Discovery and bare session summaries share a two-second budget across
optional patch reads. On `partial`, inspect `patch.unavailable`, let the
host UI respond and check the same target with `get_status` before editing.
Explicit tool calls keep their normal timeouts. A missing local instance
is not a request to register an MCP server.

The Windows panel shows local listening, local instance verification and
assistant confirmation separately. The panel cannot see the assistant's
connection. On the instrument use CHECK & COPY. On FX use TEST CONNECTION
and COPY PROMPT. Have the assistant on this computer and account check the
original port and instance ID read-only and report the product and version.
Keep the original track open. Discard stale prompts. Before an MCP edit,
match both values in list_instances and use that entry's editTarget.
Stop if the match is missing or ambiguous, even with only one instance.

COPY SUPPORT SUMMARY copies five fields for support. After local verification
use “No instance? Copy summary” only if the assistant cannot find the instance.
This records your report. It does not inspect the assistant or send anything.
Requesting the summary cancels any pending check and prompt copy. If copying
fails, manually copy the five lines before pasting. Keep the prompt, MCP
configuration and screenshots containing them private.

For an offline UI test, build the Windows targets `ErraAgentPanelTest` and
`ErraFxAgentPanelTest` (when FX is enabled). Run each with a different new
output directory as its only argument. They use simulated server identities,
processes and clipboard contents, and render the JUCE panels offscreen.

For a persistent MCP connection open the same panel or SETTINGS > AI AGENT.
Test the connection, then
merge the copied errasynth entry into your local stdio MCP host and reconnect.
The test checks the bridge and this synth instance. Your host starts the real
server on demand. The installer leaves external host configurations alone.
A client with a different config format can use the command and env fields
directly. Export Skill writes errasynth/SKILL.md into a selected parent folder.

Read errasynth://guide/start, errasynth://guide/wavetable, errasynth://guide/frames,
errasynth://guide/feedback or errasynth://guide/full via MCP resources. Clients
without resources get short hints from initialize and get_status. Verify state
first. For objective comparisons use analyze_preset with repeats=3 or 5 and
seconds <= 5 to discard a warmup and report ranges and medians. Leave hearing
off unless the target model can access WAV files. Subjective evaluation stays
with the listener.

Release builders use a 64-bit Windows Python environment with PyInstaller
(tested with Python 3.14 and PyInstaller 6.22.3). Set ERRA_BRIDGE_PYTHON to
its python.exe for pack-release.sh. pack-installer.sh --synth-only requires
the resulting AgentBridge directory. End users need no Python installation.
For portable use put AgentBridge beside the standalone executable. Run
tools/agent_workflow_test.py with the probe executable and --bridge pointing
to ErraSynthBridge.exe for an isolated protocol test.

ErraSynth opens a loopback TCP port so a script — or an AI agent — can read and
write every control by name, wire up the modulation matrix, load presets and play
notes. This is the hook for "let something outside the synth drive it".

```
[ your script / AI agent ]  ->  errasynth.py  or  MCP tools  ->  socket  ->  [ ErraSynth ]
```

The server lives **inside the plugin process**, because that is where the
parameters are. It binds `127.0.0.1` only, so nothing outside this machine can
reach it, and it starts lazily (on first audio or when the editor opens) — never in
the constructor, where host scanners would trip over it.

## Something to talk to

Start ErraSynth. The Standalone works, and so does a plugin instance inside a DAW.
The port is shown in **SETTINGS ▸ DIAGNOSTICS** (a read-only box you can select and
copy). It used to be printed on the toolbar, which read as a debug label on the row
the window is judged by - moved 2026-11-15.

Several instances can run at once. The first takes port 9765, the next 9766, and so
on for 25 ports; each writes a card to

```
%APPDATA%\ErraSynth\instances                     Windows (Roaming)
~/Library/ErraSynth/instances                      macOS
$XDG_CONFIG_HOME/ErraSynth/instances               Linux
```

so clients never have to scan. Set `ERRA_SYNTH_PORT=9800` in the environment to move
the base port. Hosted plug-ins use `<pid>-<port>-<instanceId>.json` so
closing one track cannot remove another track's registration. Standalone
and older builds can still use `<pid>.json`. Use the client for discovery.

If all 25 are taken the instance simply has no control port: it plays normally, no
card appears, and a client that looks for it finds nothing. That used to be
indistinguishable from a broken build, so it now appends a line to
`%APPDATA%/ErraSynth/control_port_exhausted.log` naming the pid and the range it
tried. Look there before believing the plugin is broken.

A card is kept fresh by the instance that wrote it (its mtime is touched every 10 s)
and swept away by a later instance once it has been quiet for 90 s **and nothing
answers on its port** (at most 100 per launch, so an old backlog clears over a few
starts rather than holding the port). The port half matters: a plugin instance whose
card was written by a build that predates the heartbeat never writes again while
being perfectly alive, and an age test alone takes it off the map. A card claiming
the port the sweeping instance itself listens on is deleted without asking — one port
has one listener, and that is us. That
matters more than it sounds: closing the plugin normally deletes its card, but a
crash, a host force-quit or the task manager leaves one behind, and nothing used to
remove those. One development machine had collected **3158 cards, 2500 of them
claiming port 9765**, and finding the live instance meant opening all of them.
Deleting a card whose instance is only frozen — a debugger break, a suspend — is
safe, because that instance writes it back on its next tick.

## The command line

No install, no dependencies — just Python 3.8+.

```bash
# run from the repo root
python tools/errasynth.py instances          # who is running, on which port
python tools/errasynth.py info
python tools/errasynth.py list --prefix filter_1
python tools/errasynth.py get filter_1_cutoff
python tools/errasynth.py set filter_1_cutoff 60
python tools/errasynth.py set filter_1_model "Ladder"
python tools/errasynth.py setmany filter_1_cutoff=60 filter_1_resonance=0.4
python tools/errasynth.py mod connect lfo_1 filter_1_cutoff --amount 0.5
python tools/errasynth.py mod list
python tools/errasynth.py import "C:/.../Rezz 3.fxp"
python tools/errasynth.py settings                       # editor preferences
python tools/errasynth.py settings flagImportGaps=false  # ...and set one
python tools/errasynth.py save "C:/.../my pad.vital" --note "brighter"
python tools/errasynth.py analyze --seconds 2            # what it sounds like
python tools/errasynth.py readout filter_1_cutoff        # why a knob is not moving
python tools/errasynth.py page MATRIX --snapshot m.png    # look at the editor
python tools/errasynth.py undo info
python tools/errasynth.py skin list
python tools/errasynth.py library wavetables                  # up to 300 relative paths
python tools/errasynth.py library wavetable_load "Wavetables/GrowlVowel 64F.errawt" --slot 1
python tools/errasynth.py sample info "C:/.../kick.wav"        # what the analyser sees
python tools/errasynth.py sample zones                        # what the engine holds
python tools/errasynth.py transcribe "C:/.../riff.wav" --bpm 128
python tools/errasynth.py export "C:/.../match.wav" --overwrite  # wav + preset + sidecar
python tools/errasynth.py note 60 --duration 1.5
python tools/errasynth.py watch --hz 20 --seconds 5
python tools/errasynth.py listen --out take.wav --seconds 2   # hearing-capable models only
```

Output is one JSON object per line so a script can parse it without flags; add
`--human` for something readable. With one verified instance, an edit needs
no selector. With several, copy `--port PORT --instance-id ID` from the same
`instances` entry.

**Migrating existing scripts.** Reads and enumeration still accept a bare
port or index. For edits, even with one instance, add `--instance-id ID`
to `--port PORT`, `--index N` or a configured `ERRA_SYNTH_PORT`. A unique
PID still resolves the current instance. Prefer port plus ID across calls.
If asked to choose, verify the window and preset before copying the
matching `cliArgs`. For MCP use `editTarget` as `instance` on every edit,
including after reconnecting. Bridge `--session PORT ID` stays unchanged.
Never retry an edit automatically when the port changes hands.

A failure carries a `code` next to the message, so a script branches on
`NO_INSTANCE` / `UNKNOWN_CONTROL` / `NOT_FOUND` instead of matching words:

```json
{"ok": false, "code": "UNKNOWN_CONTROL", "error": "unknown control: flter_1_cutoff; ..."}
```

The three `opensynth*` names predate this module and are kept only as tiny
re-export shims, so scripts and MCP configs written against them keep working:
`tools/opensynth.py`, `tools/opensynth_client.py`, `tools/opensynth_mcp.py`. The
implementation is the `errasynth_*` modules; put the new names in anything new.

## Release checks

Run these offline from the repository root with Python 3 (or set
`ERRA_BRIDGE_PYTHON` for the two Git Bash packers).

```sh
python -B -X utf8 tools/check_release.py
python -B -X utf8 tools/test_check_release.py
```

The development version follows CMake. Update `docs/product_facts.json`
and the development fields in `docs/PRODUCT_BRIEF.md` together. The public
fields follow `site/facts.json`, `site/version.json` and `latest.json` until
the next release goes public. Keep the brief's version labels stable.
The offline check also runs `check_surface.py` against the source.

* `pack-release.sh` runs the offline check with `--build-dir` before copying
  files. A missing configure stamp or a version or HEAD mismatch requires
  a fresh CMake configure and rebuild.
* `pack-installer.sh` runs it with `--package` before invoking Inno Setup.
  The folder name and VERSION.txt must agree on version, commit and dirty
  marker. FX-only builds skip the Bridge file check.
* Before publishing, run the Windows probes with a matching build and
  unpacked release folder. Smoke mode compares the stamp to the package
  commit so the pair can be retested after a website commit. It still
  requires the current CMake version. The stamp identifies the configure
  step and cannot prove that every binary was rebuilt.
  Each Windows smoke command uses a disposable profile under the build
  directory. The workflow creates its own multi-frame wavetable and tests
  discovery with and without a leftover instance card. No user bank is needed.

```sh
python -B -X utf8 tools/check_release.py --build-dir "$BUILD" --package "$REL" --smoke
```

After the GitHub release and website deployment, run the online check
manually. Point ASSETS at a folder holding both installers, both source
archives and SHA256SUMS.txt. Omit `--downloads "$ASSETS"` to check GitHub
metadata and both update feeds without comparing local SHA-256 digests.

```sh
python -B -X utf8 tools/check_release.py --published --downloads "$ASSETS"
```

### LFO changes in tracked comparisons

With Bridge 1.10.0 and the 0.4.10 engine, `capabilities.lfoShapes` enables
a single read of eight LFOs per tracked snapshot. The wire request is
`{"cmd":"mod","action":"lfo_shapes"}`. A tracked comparison reports only
changed curves under `comparison.changes.lfoShapes`. Each entry includes
before/after points, smoothing, and active, non-bypassed targets. An
empty object means no changes. Null means one or both snapshots lack
curve data. Ordinary analysis does not read LFOs.

### Grouped control reads

Bridge 1.9.5 sends one list request with up to eight prefixes.
ErraSynth 0.4.9 advertises `parameterPrefixes` and filters on the engine
side. Version 0.4.8 ignores the new field and returns all rows. The
client selects matching rows in group order in both cases. Values,
metadata and the unfiltered query are unchanged.

## Testing external control

Build ErraAgentProbe, then run python tools/agent_workflow_test.py PATH_TO_PROBE
with an optional --query for a known multi-frame table in your local library.
The test spawns its own in-memory instrument and MCP process. It never targets
the newest DAW instance. The probe drives audio on a timer without a physical
audio device. Its timing cannot validate DAW transport or real-time scheduling.

## The MCP server

[中文 Agent 接入与波表工作流](../docs/AGENT_QUICKSTART_ZH.md)

Set ERRASYNTH_PROFILE=sound in the MCP server environment for a smaller
catalogue focused on patch design. Leave it unset for all tools. This is a
discovery filter, not an access restriction. Restart the MCP server after changes.

Use `ErraSynthBridge.exe --version` to identify the CLI build without connecting.
With multiple targets, `--discover` lists per-instance capabilities. Run the
selected sessionArgs with `--help` for supported read-only examples.
First call `list_instances`. Verify version, kind, port and preset. For MCP
reads pass the selected `target` as `instance`. For edits copy `editTarget`
into `instance` on each call. Keep passing `instanceId` for module actions.
On `AMBIGUOUS_INSTANCE` or `STALE_INSTANCE`, stop and confirm the intended
window again. Listing alone never authorizes a replacement. Instances without
an ID support inspection only. Older Bridges without editTarget should use the
verified `--session PORT ID` from Copy Prompt. Hosts can share a PID.
get_status gives the three oscillator sources, modulation count,
pattern count and audio options. For a variation keep the original routes.
Bridge 1.10.0 adds read-only `get_status(preflight=true)`, also included in
`design=true`. It compares reported defaults and checks sampler zones. Review
`missing` before edits. Even `defaultsOnly` can include edited tables and curves.
This is advisory. It cannot establish saved state or guarantee complete recovery.
For a fresh sound, back up preset and pattern separately and verify any
Default you import. Parameter reset is not proof of a clean patch.

Bridge 1.13.0 includes the offline draft worker in the Windows installer. Use list_instances to check offlineDraft before starting a draft. The worker can prepare a new patch without opening a DAW or changing a live instance.

The bridge reads up to 16 parameter groups from one snapshot. The wire limit stays at eight. For LFO curves prefer op=get, preview or set. The action=get alias only reads.

Bridge 1.11.0 adds optional `design.fxChecks` to `get_status(design=true)`.
It reuses the reported effect chain and modulation routes. Each warning names
the source, destination and issues (`pluginBypassed`, `effectOff`,
`routeBypassed`, `zeroDepth`). Check `unavailable` first. Missing warnings
cannot confirm audible modulation. Compare the same phrase with the route
bypassed and with a fixed effect setting at matched loudness.

Listen to `matchedA` and `matchedB` or `matchedDry` and `matchedWet` when
available. Raw float WAVs can exceed full scale. Keep the originals for
measurement and attenuate listening copies before fixed-point conversion.

When `noteGrid` is available, `analyze_preset` with `{"grid":{}}` checks 15
single notes from one isolated snapshot. Override `grid.notes` (1–5 pitches)
and `grid.velocitiesMidi` (1–3 velocities, 1–127) with ascending MIDI integers.
Optional top-level `seconds` (0.05–5), `raw` and `wavDir` control duration,
full readings and float WAV output. Inspect full-scale and near-silent points
and same-velocity RMS spread. Recheck suspect points with repeated isolated
notes using velocityMidi/127. No user rack, chord or release measurement.

On engines advertising `waveAudition`, call the pinned `wavetable` tool with
`{"action":"audition","oscillator":1,"candidates":[{"harmonics":[1]}]}`.
Compare renders[0] with up to three additive or morph candidates. Optional
`wavDir` writes unique float WAVs in an existing absolute directory. The
instrument snapshot excludes the user rack. Random voices can vary. No live
edit occurs. Use `action=apply` with the same oscillator, latest auditionId
and selected one-based index for one undoable edit. Re-audition on stale state.

Use wavetable with action=search and query, then use a returned relative path
and the same library for action=load. This tool uses OSC 1..3. The lower-level
library tool uses slot 0..2. Compare renderId on the same build. A single
rendered frame cannot morph. For a moving texture, route lfo_1 to
osc_1_wave_frame and check the route. Search returns at most 8 items by
default. Follow nextOffset and treat a null total as unknown on older builds.


`tools/errasynth_mcp.py` lets an MCP client call the synth directly. Query
`tools/list` for the tools available in the active profile. For example,
`set_parameters(strict=true)` validates a batch and `performance` measures
callback budgets. The Python CLI's `info` returns available commands in
`cli`. Use `setmany --strict` when `capabilities.strictBatch` is true.
A rejected strict request never falls back to legacy writes. Default
`setmany` still applies valid entries individually. On partial success it
now exits 3 with `PARTIAL_WRITE`, `applied` and `errors`. Read back before
retrying. MCP includes these fields in structuredContent.

For sound design in the VST3 or standalone instrument, check the instance for
`capabilities.presetEdit` and Bridge 1.14+ for the corresponding option.
Use `set_parameters(presetEdit=true, values={"filter_1_cutoff":63})` or
`setmany --preset-edit filter_1_cutoff=63` from the first edit. Add
`dryRun=true` or `--dry-run` for a read-only preview. The instrument validates
the full batch and groups changes into one undo step without sending host
automation points. Host parameter displays may retain their last value.
Queued ordinary writes and automation still take effect. Read back with
`get_parameter` after processing resumes and before saving. Do not fall back
to ordinary writes if the option is unavailable. Use the standard path for
host automation. FX and offline drafts lack this capability.

### Continue a sound the player has edited

With Bridge 1.15+, check `tools/list` for `apply_parameter_preview` and
the selected instance for `applyParameterPreview`. Copy its `editTarget`
from `list_instances`. Use `set_parameters` to preview just the requested
controls. This example also uses `rollPhrase` and a playable preset DEMO.

```json
{
  "instance": "<editTarget>",
  "dryRun": true,
  "presetEdit": true,
  "values": {"filter_1_cutoff": {"hz": 1100}, "env_1_release": {"ms": 380}},
  "audition": {"source": "demo", "tailSeconds": 0.5}
}
```

Check `get_status.performanceSources`. For the internal PROJECT roll, use
`"source":"project"`. To keep local WAVs, add an existing absolute
`wavDir` inside `audition`. Otherwise this returns measurements.
The optional A/B uses 1–8 changed continuous controls, one pass including
rests and CC1, up to 128 notes and 30 seconds including tail. Check
`performanceSource` for ignored DEMO messages. The isolated synth render
excludes DAW clips, host effects and the user module rack. To preview just
the values, omit `audition`.

Review `valid`, `changes` and `errors`. Stop here for preview-only work.
If authorized, follow `next.tool` with `next.arguments` on the original
instance. The server applies the reviewed values by ID, once. The last
eight previews on each instance expire individually after five minutes.
The equivalent CLI is `setmany --dry-run --preset-edit` followed by
`apply-preview PREVIEW_ID` with the same port and instance ID.

On a VST3 instrument advertising `previewAudioGuard`, a change requires a
new audio block on that instance during the request. A paused transport
can still process audio. `PREVIEW_NEEDS_AUDIO` means nothing was written
or queued. Resume processing and ask for confirmation before applying
the same preview. Its expiry does not move. Never retry or fall back to
an ordinary write automatically. Only if the user explicitly requests
editing while processing is stopped, add `allowStoppedAudio: true` to
that call (CLI `--allow-stopped-audio`). Instance, expiry, conflict and
automation write checks still apply. Check the values after processing
resumes. The optional `unchanged` list identifies targets already at
the requested value that required no write.

On `STALE_PREVIEW` or `PREVIEW_UNAVAILABLE`, read back and make a new
proposal that preserves intervening edits. A timeout needs readback too.
Unrelated controls remain editable. A preview does not lock the DAW or
prevent a subsequently delivered automation point.

When a valid preview includes `controlContext.offAfter`, each key is a
module switch that would be off and its list names the changed controls.
For example, `{"filter_2_on":["filter_2_cutoff"]}` means the cutoff can
be stored even though filter 2 would stay off. Mention this before applying
the proposed values. Never turn the module on without the user's consent.
An explicit switch value in this batch takes precedence over the current
value. This hint covers selected voice filter controls and built-in effects.
It does not predict audibility or track later switch changes. Check routing
and switches again when the player makes further edits.

When the instrument advertises `parameterReadback` and the application
returns a `checkId`, let the host process audio. Before saving, run the
returned `readback.tool` with its `readback.arguments` on the same instrument.
This calls `get_parameter` with the original `editTarget` and `checkId` only.
For the source CLI use `get --check-id CHECK_ID --port PORT --instance-id ID`.
Checks are read-only, repeatable for up to five minutes and limited to the
last eight receipts per instance. A check ID cannot apply an edit.

- `matches_now` describes the current values only. Later host input can still arrive.
- For `awaiting_audio` or `pending`, resume audio processing and check again.
- On `changed`, report the expected and current values in `differences`.
  Pause any automatic save and ask which values to keep. Never write them back automatically.
- On `CHECK_UNAVAILABLE` or older versions, verify the original instance and
  read the names in `applied` manually. A replacement instance needs a new decision.

After a manual gesture or ordinary write, let the host process audio before
switching modes. A `Pending host edit` error leaves the entire batch untouched.
Sleeping does not deliver queued input. Read the affected controls again and
preview the revised batch. If undo or redo returns `HOST_EDIT_PENDING`,
resume audio processing, verify the state and retry explicitly.

Undo and redo of a preset edit affect only controls changed in that step.
`changed` reports cursor movement. Check `preserved` for any controls skipped
because of a newer write, including a host point at the same value. The host
can send such a point without any visible user action.

When the instrument exposes `get_status().oversamplingStatus`, compare
`requested` and `applied` as setting indices (0 through 3). `factor` gives
the active multiplier when `prepared` is true. It may be lower at high
sample rates. An asterisk or `pending=true` means the request has yet to
take effect. Release notes and pedals, let the tail finish and ask the user
to reopen a saved copy. Recheck before rendering a comparison. Restarting
the audio device alone can leave REAPER's running plug-in unchanged.

```sh
python tools/errasynth.py info --port "$PORT"
python tools/errasynth.py setmany --strict osc_1_wave_frame=64 osc_2_wave_frame=32 --port "$PORT" --instance-id "$ID"
python tools/errasynth.py performance --port "$PORT"
```

With `callbackMeter`, `performance` defaults to read. Only when requested,
use `performance start --port "$PORT" --instance-id "$ID"` to reset and start timing and
`performance stop --port "$PORT" --instance-id "$ID"` to freeze the report. With
`ERRA_SYNTH_PORT`, still supply `--instance-id "$ID"` for edits. Timing covers audio callbacks,
not overall CPU usage.


`tools/check_surface.py` compares the registry, CLI subcommands and plugin
help table. It checks declarations. The probe tests verify runtime behavior.
`listen` is **not listed by default**: it appears in `tools/list`
only when the server is started with `ERRASYNTH_HEARING=1` (see the hearing loop below).

| tool | what it does |
|---|---|
| `list_instances` | every running instance (standalone, and each DAW instance) with pid, port and preset |
| `get_status` | identity, patch overview, capabilities and next steps |
| `wavetable` | status, search by path or rank (bright, dark, moving), load, generate from harmonics, verify and save. Writes require an explicit port and OSC 1..3 |
| `wave_frame` | get, preview or set a Wave Source at position 0..256 (0..255 without waveFrameEndpoint). Patch sine partials or replace 2048 samples. Set group interpolation with morph=hold/time/spectral. Writes require a pinned port and current source revision. |
| `lfo_shape` | get, preview or set 2..100 points on LFO 1..8. Use [phase, level, optional power]. Pin the port to write. Routing is separate |
| `list_parameters` | the control surface with ranges, units, enum labels and values |
| `get_parameter` / `set_parameter` / `set_parameters` | read and write |
| `reset_parameters` | defaults, all or by prefix |
| `readout` | why a driven control reads differently from its slider position |
| `undo` | the editor's stack: `undo` / `redo` / `info` |
| `list_modulation_sources` / `list_modulation_destinations` / `list_modulation_connections` | the matrix |
| `connect_modulation` / `set_modulation` / `disconnect_modulation` | make the patch move |
| `import_preset` / `get_preset_name` | `.fxp` (Serum 1), `.SerumPreset` (Serum 2), `.vital` |
| `save_preset` | write the live state out; the extension picks the format |
| `analyze_preset` | render it offline and read back level, spectrum and stereo |
| `export_result` | render **once** and write wav + preset + sidecar: a result that can be handed over |
| `library` | the four on-disk libraries: browse, list wavetables, load one into a slot, save one back |
| `sample` | measure an audio file, or cut it into a playable zone kit |
| `transcribe` | audio file in, notes onto the piano roll (slow: decodes the file) |
| `generate_sound` | AI audio into the sampler — slow, and it suspends audio while it runs |
| `editor_settings` | read or set the editor preferences in `settings.json` |
| `list_skin_colours` / `set_skin_colours` / `set_skin_style` / `load_skin` | the look |
| `pattern` | the piano roll's notes: get, set, clear, or export a pass as `.mid`. Up to 64 bars (1..1024 steps / 1..24576 ticks) and 2048 notes; omitting `length` on `set` grows the pattern to fit the last note, and the reply's `droppedOver` / `droppedFull` count anything discarded |
| `play_note` / `all_notes_off` | audition what you changed |
| `page` | bring a page forward; a snapshot comes back as an **image** the model can look at |
| `watch` | sample control changes for N seconds, capped at 30 s / 500 events |
| `listen` | **hearing-capable models only** (`ERRASYNTH_HEARING=1`): record live output to a wav and return its path; text-only models use `analyze_preset` |
| `collect_diagnostics` | plan (writes nothing) or write the diagnostics bundle |

Every tool also takes `instance` — `"pid:16332"` or `"port:9766"`, from
`list_instances` — and without it the newest instance answers. That matters
because two at once is normal (the standalone while building, the plugin in a DAW
while checking the result) and both answer `ok:true`: editing the wrong one is
silent, not an error.

Slow tools do not freeze the session. `generate_sound` waits up to five minutes on
an external service and `transcribe` decodes a whole file; both run on a worker
thread (eight of them), so `tools/list` and calls aimed at another instance keep
answering while one render is in flight. Replies carry their JSON-RPC `id` and may
arrive out of order.

The plugin side no longer queues them either: each connection it accepts is
served on its own thread, so two calls to the *same* instance genuinely overlap.
Two requests on the same *connection* still go one at a time, and the five heavy
commands (`analyze`/`render`/`export`/`transcribe`/`generate`) take turns with each
other — see "Six ways this reads wrong". Each call the Python client makes opens
its own connection, which is why parallel tool calls do not wait for one another.

A failing call comes back with `isError: true`, the code as a prefix
(`[UNKNOWN_CONTROL] unknown control: ...`), and the same pair in
`structuredContent` for clients that parse it.

## Two rules the port enforces on its own

**Every socket needs the instance's token.** Each instance binds to 127.0.0.1
and writes its own discovery card in the account's profile. A missing or invalid
token produces `[UNAUTHORIZED]`. The server closes the connection after three
failures. Keep discovery files private. Report only the test result and code.

You never type it. `errasynth_client.py` reads the card, sends the token, and
re-reads it once if an instance restarted on the same port. The AI page does not
need one — it dispatches in-process, which is already inside the boundary. The
one thing this does not defend against is another process running **as you**:
it can read the card too. That is the same trust boundary as your `~/Documents`.

**A path you name is written only if it is a file this server makes, in a folder
you own.** `save`, `export`, `analyze`'s `wav`, `generate`'s `path`,
`diagnostics collect` and `page snapshot` all take a path from the caller, and
all six refuse (with `[PATH_REFUSED]`):

| rule | why |
| --- | --- |
| the extension is one of `wav aif aiff flac mp3 ogg fxp vital errasynth errawt mid midi json zip png` | a preset dropped into the Startup folder runs at next login; an `.exe` overwritten in Downloads is a program the user cannot start |
| the path is inside your home folder, the temp folder, or the ErraSynth content tree | the same write with a different name is still a write outside the user's files |
| it is not under `AppData`/`Library` (except ErraSynth's own folders), `.ssh`, `.gnupg`, `.git`, `~/Library/LaunchAgents`, an `autostart`/`Startup` folder | those hold credentials or code that runs without being asked |

`settings` cannot move `contentDir`/`generatedDir` out of that set either — they
are write roots, so moving one would be a way around the rule. The user can still
move them from the SETTINGS page; the port cannot.

Reads are not restricted, and that is deliberate: no command returns a file's
bytes. `import` parses a preset, `sample` and `transcribe` decode audio, and
`diagnostics` reports what it *would* collect. A read here is an oracle about one
file, not a copy of it.

One credential rule sits next to these: `generate` will not send the key stored
in SETTINGS to an `endpoint` the request chose. Overriding both is fine (it is
then the caller's own key); overriding only the address used to be a way to post
someone else's key to a host of your choosing.

**An `endpoint` that arrives with the request may only name a machine on this
network.** Loopback, a private address, or a name only the local resolver answers
(`tts-box`, `nas.local`) — anything else comes back `[ENDPOINT_REFUSED]`. That is
exactly the set for which *the caller could have made this request itself* is
true, so allowing it costs nothing, and it is where every self-hosted TTS lives.
A service on the internet goes into SETTINGS first (`settings genEndpoint=…`):
a configured endpoint persists, shows on the AI page and survives a restart,
while a parameter is a one-off that leaves no trace. The same host spelled out in
the request counts as configured and passes.

Only `http`/`https` is reachable at all, for either source. `file:` is refused
because `URL::createInputStream` would serve it by reading the disk and the body
would come back through the JSON error path — a local file reader by accident.
A download address the *service* hands back (`{"url": "…"}`) is held to the same
rule, since that address is not something the user typed.

One thing this does not cover: what is written into SETTINGS is not
second-guessed, because that is how the user configures a public service at all.
So "configure an odd host, then generate" is allowed — deliberately, and it is
two steps that leave a visible, persistent record rather than one request that
leaves none.

Claude Desktop / Claude Code style config:

```json
{
  "mcpServers": {
    "errasynth": {
      "command": "python",
      "args": ["<repo>/tools/errasynth_mcp.py"]
    }
  }
}
```

Pin one instance by adding `"env": {"ERRA_SYNTH_PORT": "9766"}`.

## Seven ways this reads wrong

Each of these is a place where the reply is not the error you expect, so an agent
that only checks `ok` draws the wrong conclusion and keeps going.

| you send | what actually happens |
| --- | --- |
| `pattern` with `units:"beats"` | **Not rejected.** `units` only knows `ticks` and steps: anything else, including `beats`, is silently read as steps. `step`/`steps` are always steps whatever `units` says; `start`/`length` follow it. |
| `mod connect` without `amount` | The link is made at the **destination's** default depth, not at 0 or at full. `amount:0` is a link that exists and does nothing — `disconnect` is how a link goes away. |
| `mod curve op=set` with two-element points | A point is `[x, y]` or `[x, y, power]`, and a two-element point is **linear** (power 0), not "keep the bend it had". `power` also exists on its own as `mod set …, power: …` for the whole link — two different degrees of freedom, easy to confuse. |
| `save` to a name you already used | Refused unless `overwrite:true`. An extension outside `.vital`/`.errasynth`/`.fxp` is replaced, not rejected: `save x.bat` writes `x.vital`. So "did it write what I asked" is a question about the reply's `file`, not about your string. |
| a note held with `--duration 4` | The hold is the client's: `note` has no duration field. A client killed mid-hold leaves the note down; `allnotesoff`, or `note` `action:"release"`, lets go of everything the port pressed. |
| `generate` with an internet `endpoint` | Refused, not attempted: an address sent with the request may only name this network. Setting it in SETTINGS instead (`settings genEndpoint=…`, then leave `endpoint` out) is the path that works, and it is not checked. |
| two requests at once | Depends on whether they are on the same connection. Two **connections** run in parallel: a `get` from a second one answers immediately while the first sits in a 320 s `generate`. Two requests on the **same** connection are still answered in order, one at a time — a socket is a queue. And the five heavy commands (`analyze`/`render`/`export`/`transcribe`/`generate`) take turns with each other, because `analyze` suspends audio while it renders and `generate` loads a preset when it finishes; two at once is a race, not a speedup. |

## Closing the loop: `analyze_preset`

Use watch for parameter events, analyze_preset for offline measurements and
listen for live plugin output if available. A WAV with frames can be silent.
Check receivedFrames, signalDetected, ended, shortfallFrames and dropped.

It renders the loaded patch offline (or imports `path` first, so one call covers
"load this and tell me what it sounds like") and returns `rmsDb` / `peakDb` /
`crest`, `zcr`, `attackMs`, `centroidHz` / `bandwidthHz`, `bandsDb` (8 log bands
from 40 Hz up), and `midRms` / `sideToMidDb` / `correlation` for stereo, plus
`fingerprint` — a coarse id over all of them.

It answers **"did this move, and which way"**, not "is this good":

| reading | means |
|---|---|
| higher `centroidHz` | brighter |
| longer `attackMs` | slower to speak |
| higher `sideToMidDb` | wider |
| `fingerprint` changed | something moved at all |
| right level, wrong shape | usually the wavetable did not load |
| right shape, wrong level | usually the master trim is off |

Two caveats that matter when reading it. The level figures are averaged across
channels on purpose, so a wide patch does not read as louder than the same patch
in mono — which also means they are **blind to stereo**; `sideToMidDb` is the
number that moves for a width, spread or stereo-shifting control.

And the render is **not bit-reproducible**. Repeated renders of one unchanged
patch do not agree: the reading lands on a small set of values rather than
scattering freely. Measured on a steady single-oscillator stimulus with a flat
envelope and no effects, six renders of a frozen configuration gave four
distinct fingerprints over these readings:

```
rmsDb      -12.55  -9.08  -6.48  -6.48  -9.11  -6.48     spread 6.07 dB
centroidHz  444.1  401.5  444.1  444.1  401.5  444.1     spread 42.6 Hz
```

Two explanations were tested and both were wrong. It is not a leftover
modulation routing — the matrix was verified empty, and clearing it changed
nothing. It is not voices left sounding by the previous render either —
sending an explicit `all_notes_off` between renders did not remove the second
state, although it did make the tail of the run converge, which is the clue that
the engine is *settling* rather than behaving randomly. It is also not the MCP
layer's doing: the client library produces the same set of readings for the same
command.

The practical rules follow from that, and they are what `verify_mcp_analyze.py`
implements. Render more than once and compare **medians**. Test a change by
asking whether its reading falls **outside the set** the unchanged patch
produces — for a measurement that lands on discrete states, "is this one I
already get without changing anything" is the only question with an exact
answer. Keep the size of the margin in mind too: the centroid axis is the
sharper of the two (42 Hz of scatter under a 444 Hz reading, so a 224 Hz move is
5x the spread), while `rmsDb` scatters in dB and clears its bar by only 1.3x to
2.7x depending on the run — it is the weaker axis either way. And `fingerprint`
is a hint that something moved, not proof — it differs between identical
renders. The first render after a parameter change is a step transient on top of
all this, so discard it as well.

Whether the result sounds *good* is not in any of these numbers. That call
belongs to the user — the agent should report the readings and let them decide.

## Listening to the output: `listen` (hearing-capable models only)

`analyze_preset` is the closed loop for a **text-only** model: numbers in, numbers
out. A model that can actually *hear* audio has a second loop: `listen` captures
the synth's live output as a standard 16-bit WAV and hands back its path, so the
model can listen to what it changed.

**HEARING-CAPABLE MODELS ONLY — hard gate.** Call `listen` only if you have native
audio perception. A text-only model must **not** call it, must not enable it "just
in case", and must not base decisions on audio it cannot perceive — hearing numbers
is not hearing sound. Enabling the loop without audio perception lowers accuracy
and wastes budget. The hearing model's loop is:

```
change parameters -> listen(seconds=1..3, wav=<path>) -> hear the wav -> adjust -> repeat
```

The gate is enforced in two layers:

| layer | what it does |
|---|---|
| **tool exposure** | `listen` is in the registry but `tools/list` omits it unless the MCP server is started with `ERRASYNTH_HEARING=1`. A direct `tools/call` for it without the variable is refused with `LISTEN_DISABLED`. A text-only model's tool list therefore does not contain it at all. |
| **description + docs** | the tool description, the wire `help` entry and this section all state the prohibition, for the case where an integrator enabled the variable for a model that turns out not to hear. |

What `listen` is and is not:

| | `listen` | `analyze_preset` | `export_result` |
|---|---|---|---|
| what it captures | what is **playing now**: pattern, modulation movement, host transport, any notes driven by the UI | one offline-rendered note | one offline-rendered note, with preset + sidecar |
| what it returns | a `.wav` path on this machine | numbers (`rmsDb`, `centroidHz`, ...) | wav path + preset path + numbers |
| who it is for | models that can hear audio | text-only models | either |

Bounds and caveats: `seconds` is 1–30 (default 2); `hz` is 1–60 (default 20); the
client writes the wav and returns its absolute path, never base64 in the tool
result. It does not take `heavyCommandLock` and does not suspend audio — but the
heavy commands (`analyze`/`export`/`transcribe`/`generate`) do suspend audio, so a
listening window that overlaps one is silent (not a fault). In a DAW the host
transport must be rolling. The wav write is checked against the same path
whitelist as the plugin's own writes (`PATH_REFUSED` outside home/temp/content).
Use short windows and always bound by `seconds`; never leave a listener running.
The model reports what it heard — whether it sounds good is the user's call.

## Why an agent can use this without a manual

Everything is self-describing. `list_parameters` returns each control's range,
units and — for the 322 enum controls — the allowed labels:

```json
{ "name": "filter_1_model", "display": "Filter 1 Model",
  "min": 0, "max": 7, "value": 0,
  "labels": ["Analog","Dirty","Ladder","Digital","Diode","Formant","Comb","Phaser"] }
```

So it can send `{"name":"filter_1_model","value":"Ladder"}` rather than guessing
that 2 means ladder. Both the raw control id (`filter_1_cutoff`) and the human label
(`Filter 1 Cutoff`) resolve.

## Wire format

One JSON object per line, in both directions. Every request gets exactly one reply.

```jsonc
-> {"cmd":"set","name":"filter_1_cutoff","value":60}
<- {"ok":true,"name":"filter_1_cutoff","value":60}

-> {"cmd":"list","prefix":"delay"}
<- {"ok":true,"count":13,"params":[ ... ]}

-> {"cmd":"watch","on":true,"hz":30,"prefix":"filter_1"}
<- {"ok":true,"watching":true,"hz":30}
<- {"event":"changed","values":{"filter_1_cutoff":72}}
```

Send `{"cmd":"help"}` for the full command list. Any request may carry an `"id"`,
which is echoed back.

Commands: `hello` `info` `help` `ping` `list` `schema` `get` `readout` `set`
`setMany` `reset` `mod` `import` `save` `preset` `undo` `redo` `undoInfo` `note`
`pattern` `transcribe` `analyze` `render` `export` `sample` `page` `library`
`generate` `diagnostics` `skin` `settings` `watch` `listen`. `help` is the authority, and
it is generated next to the code that implements each command;
`tools/check_surface.py` fails when a command is implemented but missing from
`help`, or present in `help` but on neither of the other two surfaces.

`watch` pushes changes as they happen, including changes made by the GUI or by a
different client — so a tool can react to a human turning a knob.

`listen` is the second push command: after its reply the same connection receives
`{"event":"audio","seq":N,"sampleRate":48000,"channels":2,"format":"s16le","frames":960,"b64":"..."}`
lines at `hz`, ending with `{"event":"audio_end","reason":"seconds","seq":N}`.
`format` is `s16le` (default) or `f32le`; `channels` is 1 (mono mix) or 2 (stereo).
Slow readers are skipped, not blocked: when a reader falls more than the 2 s ring
behind, the oldest frames are dropped and counted in `"dropped"`.

## Poking at it by hand

The protocol is plain text, so nothing is needed to debug it:

```bash
printf '{"cmd":"list","prefix":"filter_1_cutoff"}\n' | nc 127.0.0.1 9765
```

## Seeing the editor without looking at it

The three scripts below drive the Standalone build and photograph it, so a change
to the UI can be checked without a human watching. They need Pillow.

```bash
python tools/shoot_ui.py out [TAB ...]     # launch, click a tab, capture
python tools/shoot_tabs.py [TAB ...]       # one process per tab, all seven by default
python tools/verify_rack.py out.png        # drive the FX strip, then capture
python tools/verify_import_report.py DIR   # the mapping report: panel + preference
```

`ERRA_SYNTH_TAB` is read when the editor is built, so `shoot_tabs.py` starts one
process per page rather than clicking — `PostMessage` does nothing to a JUCE tab bar.
`ERRA_SYNTH_REPORT=1` is the same trick for the import report: it opens the panel
as soon as an import has written one, because a button cannot be clicked from a
test either.

`verify_rack.py` is the pattern worth copying for any control that must agree with
the engine: write over the control port, **read the values back**, and only then
photograph. A photo of a widget that never received the write proves nothing.

`verify_import_report.py` also reads a colour off the pixels, for the one thing a
photo alone cannot settle: the report badge must **change** when the preference
changes, and "it looks different to me" is not a check. It reads the button's
dominant fill and converts it back into flagging (warm) or quiet (grey).

Two traps this code already handles:

- The window is captured with `PrintWindow(PW_RENDERFULLCONTENT)`, not `ImageGrab`,
  so a full-screen game in the foreground does not end up in the picture.
- On a 150%-scaled display the frame must come from
  `DwmGetWindowAttribute(DWMWA_EXTENDED_FRAME_BOUNDS)`. That call returns `0x0`
  until DWM has composited the new window, and PIL then fails with "cannot write
  empty image" — so the frame is polled, and a window that still reports nothing
  is restored and retried once.

## Measuring what a conversion loses

Three scripts answer "what does a Serum preset lose on the way in", each from a
different angle. Run them against a started ErraSynth; they write to `reports/`.

```bash
python tools/missing_wavetables.py      # which referenced assets do not resolve
python tools/scan_conversion_gaps.py    # import the whole library, count the notes
python tools/scan_dead_slots.py D:/vital  # engine slots declared but never wired
```

Those are the aggregate view. For one preset — the question you have while fixing
one thing — use `explain_import.py`, which prints the converter's notes in order
and takes several presets per launch so one startup covers a batch:

```bash
python tools/explain_import.py "Factory/Arp/ARP - Aardvark.SerumPreset" --grep Bode
```

The same notes are what the editor's **import report** shows, so a user who never
opens a terminal can still find out what an imported preset lost. The vocabulary is
the converter's own and is not re-invented for the UI: a note's first word is the
kind, `SerumTables.h`'s filter targets carry a `fidelity` field of `exact` /
`approximation` / `character` / `unsupported` (measured: 21 / 45 / 14 / 4), a note is
emitted only when the fidelity is not `exact`, and `conflict` and `unknown` appear
only at run time. `Source/ImportReport.h` sorts those into two outcomes — what is
**gone** and what is merely **different** — because that is the split a user acts
on, and the panel opens the first and folds the second.

A fourth needs no plugin at all, because the answers are in the presets:

```bash
python tools/missing_modules.py           # what each unsupported effect carries
python tools/missing_modules.py Bode      # just the matches
python tools/missing_modules.py --dump FXBode   # raw JSON of one instance
```

`missing_modules.py` decodes `.SerumPreset` off disk (`XferJson` container ->
zstd -> CBOR) and reports, per module type, how many presets use it, the union of
parameters it carries, and the range each parameter takes in practice. The
parameter list *is* the specification for adding the module, and the observed
range says whether a control is normalised or in Hz — so this replaces guessing
from the converter's own "unsupported" notes, and it costs seconds rather than a
rebuild. Two things to know about reading it: `plainParams` holds only the
differences from the module defaults, so a parameter being present means it is
*not* at its default (and an absent one tells you nothing about its value); and
`FXSplit*` shows up under its own names because the converter flattens splitters
into the chain on purpose.

Two more read the library without a plugin, and one of them closes a loop that is
easy to leave open — the converter's *own* description of what it did:

```bash
python tools/serum2_corpus_stats.py                  # what the library uses, feature by feature
python tools/verify_serum2_osc_engine.py             # what the file says each oscillator runs
python tools/verify_serum2_osc_engine.py --notes reports/serum2_presets.csv   # ...and what the plugin said
```

`serum2_corpus_stats.py` is the library-side counterpart to the plugin-side walk:
how many presets run each oscillator engine, how many use the LFO/Macro slots Vital
has no room for, how many modulation slots and FX routes a preset typically has, and
which FX module types appear at all. `verify_serum2_osc_engine.py` compares the
engine a preset's file declares against the engine the import report names, so a
note that never fires and a note naming the wrong engine both show up; with
`--notes` it takes the per-preset CSV a scan writes and exits non-zero on any
disagreement, which makes it usable as a regression test.

★ Both are offline, and neither is worth much if it talks to the wrong binary. A
plugin loaded in a DAW registers an instance card and answers the control port just
like a standalone (see "Something to talk to"), so *anything that launches its own
build must also check which exe a pid is running* — `QueryFullProcessImageNameW`,
not discovery order. A scan that skips this measures whatever build the DAW happens
to have loaded, and every number still looks plausible.

Adding an effect crosses three layers, and each layer has a tool that answers for
it. `design_hilbert.py` derives the Hilbert network's coefficient tables and
prints the closed-form image rejection, which is the only way to know that part is
right before there is anything to listen to. Once the module exists,
`verify_freq_shifter.py` re-implements it in Python from its difference equations
and compares spectra, and `verify_freq_shifter_live.py` drives the real plugin
through the control port and measures the shift in Hz — including the check the
ear is worst at, that a frequency shift is *additive* rather than a pitch shift
(two different notes must move by the same number of Hz, not by the same ratio).
`verify_bode_import.py` then closes the loop from the other end: it reads the
Serum parameters back out of a preset with its own copy of the mapping rules,
imports it, reads the controls back and compares, so a unit conversion that is off
by a factor of 100 is caught even though it produces no note at all.
`verify_width.py` does the same job for the one-parameter case — reverb width —
where the question is only whether the number on the knob reached the engine.

`verify_mcp_analyze.py` asks the same question of the *agent* surface rather than
of the audio. It speaks MCP over stdio to `tools/errasynth_mcp.py` and checks, in
order:

| step | question |
|---|---|
| 0 | is the stimulus loud enough for a spectral reading to mean anything? |
| 1 | is `analyze_preset` in the tool list, and does `initialize` / `tools/list` work? |
| 2 | does a bad preset path come back as a tool error naming the problem, leaving the server alive? |
| 3 | do the arguments reach the engine unaltered, does the payload carry the same 28 fields, do its redundant fields still agree with each other, and does it match the client library on some of sixteen flushed pairs? |
| 4 | how far apart do repeated renders of one unchanged patch land? |
| 5 | does moving one control move the right number, clear of that scatter? |
| 6 | does `path=` import first and then measure what it imported? |

Step 3 is the one worth understanding, because the obvious versions of it fail.
Comparing the tool against the library pairwise on consecutive renders
**always** disagrees — the engine moves state on every render, so the two calls
sit one render apart by construction. Comparing sets of states over a finite run
is a **sampling race**: 6 renders do not saturate a space of 4 states, and 20
renders gave one path 4 states and the other 3. What does work is a payload that
checks itself. `rmsDb == 20log10(rms)`, `peakDb == 20log10(peak)`,
`crest == peak/rms`, `sideRmsDb == 20log10(sideRms)`,
`sideToMidDb == 20log10(sideRms/midRms)` and
`samples == requestedSeconds * sampleRate` all hold for whatever the render
produced, so they hold in every state, and a value that was rescaled, rounded or
unit-converted on the way through breaks at least one of them — deterministically,
on the first payload. The paired comparison is kept as a weaker second opinion,
because it is the only check that compares the two paths value by value; it is a
coin toss (measured between 1 of 6 and 7 of 16 across four runs), so its bar is
one match out of sixteen, and every disagreement has to be a whole state flip
rather than a small structured discrepancy.

It uses a steady single-oscillator stimulus rather than the default patch, for
the reason in the caution below: the default patch is not a steady signal, so a
brightness test on it would be measuring scatter.

One caution when measuring, learned the hard way: the **first** offline render
after a parameter change is a transient. It reports the zero-crossing rate at
exactly half and spreads the energy across several bands, so a single reading
looks like a *wrong* answer rather than a stale one. Repeated-measurement code
has to discard one render before taking its median.

How repeatable the *later* renders are depends on how much of the engine's
settling the reading can see, which is why two parts of this directory say
different things about it. Make the stimulus a near-sine and the rest repeat to
the last digit — `verify_freq_shifter_live.py` gets `110.14` five times running,
then `440.55` five times running. Read a harmonically rich render instead and
they land on a small set of discrete states: six renders gave `-6.48 / -9.08 /
-12.55` dB over two centroids, and longer runs produced four distinct
fingerprints. Either way the level is stable to about 0.06 dB **within** a state;
it is the state that moves. So discard one render, take a median, and test a
change against the *set* of readings the unchanged patch produces rather than
against a single number — which is what `verify_mcp_analyze.py` does.

`bode_defaults.py` reads like a hack and is not. Serum writes only the parameters
that differ from its defaults, so if one extreme of a parameter's range has never
been stored anywhere in the library, that extreme is the default. The script
prints what is never stored, which is how the Bode defaults were recovered with
Serum not installed — the manual's screenshots cannot serve, because their knobs
are not drawn at the defaults either.

Note every tool that talks to a *running* instance shares one trap: a DAW with an
older build of the plugin loaded answers on the control port and identifies
itself as ErraSynth just the same, so a run can silently describe the wrong
binary. Instances launched here are matched by pid (`shoot_ui.launchStandalone`),
`explain_import.py` prints which pid, parameter count and version replied, and
**the host parameter count is the quick fingerprint** — a build missing a newly
added parameter reports one less.

Two ways to fall into it, and both were hit while adding the tenth effect. A tool
that launches and then asks *the newest discovered instance* can land on the card
of a process that has already exited and been replaced. And a tool that only
*connects* — `verify_freq_shifter_live.py` takes `--port` and does not launch
anything itself — will attach to whatever stale card is lying in
`%APPDATA%/ErraSynth/instances` and report `controls 772` for a build that has
785. The reliable pattern is the one in the workspace's `_with_live.py`: launch
the freshly built exe as a child of the process that stays alive for the whole
test, wait for *its* pid to appear in a *new* card, then pass that port down.
Launching from a shell that exits immediately does not work either — the child is
killed with its parent, leaving the stale card behind, which is precisely what
makes the next run attach to a dead build.

`scan_conversion_gaps.py` is the one to read first: it imports every preset and
tallies the converter's own notes, so a gap is reported by the code that hit it
rather than guessed at. Its output separates gaps by cause, which matters because
the causes need very different work:

- **parameter not exposed** — the DSP is already there, only a control is
  missing. Cheapest by far: `stateToJson` writes every control by name, so save
  and load come free, and `setUpHostParameters()` builds one host parameter per
  engine control, so the plugin side comes free too. `reverb.h` declares a
  `kStereoWidth` input that nothing reads — that is the shape of this category.
- **module absent** — nothing in Vital does this, but it is self-contained DSP.
  For an effect module this is never purely additive, though: the chain has one
  instance per type, so the module needs a slot, and the last slot is the ceiling
  described below. Serum 2's Bode was the last effect in this category and is now
  converted: the Hilbert network lives in the fork's `frequency_shifter.cpp`,
  `bode()` in `FxpVitalFx2.h` maps the twelve manual-listed controls onto it, and
  `verify_freq_shifter.py` plus `verify_bode_import.py` are the two halves of the
  check (the DSP against an independent model, the mapping against the presets).
  Three parts are approximations and say so in a note rather than dropping
  silently: on this side DIR and WIDTH share one stereo-separation control,
  Retrig is not modelled at all, and BPM sync takes the stored delay time as
  seconds.
- **capacity or architecture** — the count of macros, LFOs or effect slots is not
  what this preset needs. `utils.h`'s `kMaxOrderLength = 10` is a hard ceiling on
  effect slots: the chain order is Lehmer-coded into one float, and 11 factorial
  already exceeds a float's 24-bit mantissa. **Ten are in use now, so the next
  effect module has to change the encoding** rather than take a slot.
  Growing the chain has a worked example in the tree: `load_save.cpp` re-encodes
  the order when it sees a preset saved before the new effect existed, which is
  what the 0.3.4 change did when `kFilterFx` was inserted and the chain went from
  eight to nine. Read that gate closely if you write another one: it keys off the
  *presence of a control*, not off the version number, because this tree saves the
  sentinel version `99999.9.9` — `JuceHeader.h` overrides `ProjectInfo`, so a
  preset saved here never compares as older and a version-gated migration would
  never run.
  Note the effect *buses* (rack 1 and 2) are a separate architecture gap of their
  own — Serum 2's are parallel and Vital's chain is serial, and the converter
  does not walk them at all.

`scan_dead_slots.py` finds the first category automatically. It reads each
processor's input enum and counts how often each slot is named anywhere in the
tree; two or fewer uses means the DSP never reads it, and a parameter for it can
be added without writing any DSP at all.

## Notes

- `import` can read any file path. Reads are not gated on purpose: no command
  returns a file's bytes, so a read here is an oracle about one file rather than a
  copy of it, and the paths that get written are checked (see PATH_REFUSED). If
  this were ever exposed beyond loopback, reads would need the same treatment.
- Control writes are per-value, so this drives parameters at UI rates (~tens to
  hundreds of Hz). Audio-rate movement is what the LFOs and the modulation matrix
  are for — use `connect_modulation` to make the engine do that work.

### Oscillator cutoff regression

Run `python -B tools/harmonic_cutoff_test.py BUILD/ErraAgentProbe.exe` or use
`check_release.py --smoke`. Disposable probes render MIDI 105 at 44.1, 48,
88.2 and 96 kHz for each requested oversampling setting. The second and
sixth partials must retain their levels within 0.5 dB. The seventh must
stay below -80 dBc at its alias frequency or, for double host rates, at
its actual frequency. This checks the existing oscillator bandwidth policy.
Use `--standard-only` for older probes and `--output FILE` for JSON results.

### Wavetable endpoint regression

Run `python -B tools/wave_endpoint_test.py BUILD/ErraAgentProbe.exe` to test
positions 255 and 256 independently at 48 and 44.1 kHz. Two source keys at
0 and 255 render 256 frames. Inserting a key at 256 yields 257 rendered
frames. The test checks preview, revision guards, undo/redo, snapshot
reload and the actual output frequencies using temporary instances.

### Wavetable component editor

Run `ErraAgentProbe.exe --wave-chain` in a Windows desktop session.
The test opens temporary JUCE menus, simulates mouse events and returns
menu action IDs through the modal loop. It checks the source spectrum,
modifier and group order, removal guards, undo/redo, a stale menu and
project state reload. It also drags all 11 modifier controls, exercises
six mode switches, checks that a competing edit wins during a drag,
and compares all wavetable samples after native preset reload.
An optional second argument is a new absolute PNG
path for a snapshot of the editor. The test uses an in-memory processor.

### Preset toolbar regression

Run `ErraAgentProbe.exe --preset-bar` on Windows to check the text buttons'
centre hit targets, the settings and report callbacks, and a minimum preset
field width of 220 logical pixels at the editor's design width.

### FX editor regression

Run `ErraAgentProbe.exe --fx-editor` in a Windows desktop session.
It checks all ten cards against the full control map, verifies that selecting
a card preserves undo history, and tests the power switch and double-click.

### Knob readout regression

Run `ErraAgentProbe.exe --knob-readout` on Windows to check drag ownership,
edge placement, stable readout width and compact controls. An optional new
absolute PNG path captures the OSC page with oscillator 1's level held.
