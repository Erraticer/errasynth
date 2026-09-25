# OpenSynth external control

OpenSynth opens a loopback TCP port so a script — or an AI agent — can read and
write every control by name, wire up the modulation matrix, load presets and play
notes. This is the hook for "let something outside the synth drive it".

```
[ your script / AI agent ]  ->  opensynth.py  or  MCP tools  ->  socket  ->  [ OpenSynth ]
```

The server lives **inside the plugin process**, because that is where the
parameters are. It binds `127.0.0.1` only, so nothing outside this machine can
reach it, and it starts lazily (on first audio or when the editor opens) — never in
the constructor, where host scanners would trip over it.

## Something to talk to

Start OpenSynth. The Standalone works, and so does a plugin instance inside a DAW.
The port is shown in the toolbar next to the preset name (`control :9765`).

Several instances can run at once. The first takes port 9765, the next 9766, and so
on; each writes a card to

```
%APPDATA%\OpenSynth\instances\<pid>.json          Windows (Roaming, not Local)
~/Library/OpenSynth/instances                      macOS
$XDG_CONFIG_HOME/OpenSynth/instances               Linux
```

so clients never have to scan. Set `OPEN_SYNTH_PORT=9800` in the environment to move
the base port.

## The command line

No install, no dependencies — just Python 3.8+.

```bash
python opensynth/tools/opensynth.py instances          # who is running, on which port
python opensynth/tools/opensynth.py info
python opensynth/tools/opensynth.py list --prefix filter_1
python opensynth/tools/opensynth.py get filter_1_cutoff
python opensynth/tools/opensynth.py set filter_1_cutoff 60
python opensynth/tools/opensynth.py set filter_1_model "Ladder"
python opensynth/tools/opensynth.py setmany filter_1_cutoff=60 filter_1_resonance=0.4
python opensynth/tools/opensynth.py mod connect lfo_1 filter_1_cutoff --amount 0.5
python opensynth/tools/opensynth.py mod list
python opensynth/tools/opensynth.py import "C:/.../Rezz 3.fxp"
python opensynth/tools/opensynth.py settings                       # editor preferences
python opensynth/tools/opensynth.py settings flagImportGaps=false  # ...and set one
python opensynth/tools/opensynth.py note 60 --duration 1.5
python opensynth/tools/opensynth.py watch --hz 20 --seconds 5
```

Output is one JSON object per line so a script can parse it without flags; add
`--human` for something readable. `--port` / `--pid` / `--index` pick an instance
and may be given before or after the subcommand.

## The MCP server

`opensynth_mcp.py` exposes the same thing as 17 native tools, so an MCP-capable
agent can call them directly instead of shelling out:

| tool | what it does |
|---|---|
| `get_status` | pid, port, preset, control count, other instances |
| `list_parameters` | the control surface with ranges, units, enum labels and values |
| `get_parameter` / `set_parameter` / `set_parameters` | read and write |
| `reset_parameters` | defaults, all or by prefix |
| `list_modulation_sources` / `list_modulation_destinations` / `list_modulation_connections` | the matrix |
| `connect_modulation` / `set_modulation` / `disconnect_modulation` | make the patch move |
| `import_preset` / `get_preset_name` | `.fxp` (Serum 1), `.SerumPreset` (Serum 2), `.vital` |
| `editor_settings` | read or set the editor preferences in `settings.json` |
| `play_note` / `all_notes_off` | audition what you changed |

Claude Desktop / Claude Code style config:

```json
{
  "mcpServers": {
    "opensynth": {
      "command": "python",
      "args": ["C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth/tools/opensynth_mcp.py"]
    }
  }
}
```

Pin one instance by adding `"env": {"OPEN_SYNTH_PORT": "9766"}`.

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

Commands: `hello` `info` `help` `list` `schema` `get` `set` `setMany` `reset`
`mod` `import` `preset` `note` `watch` `ping`.

`watch` pushes changes as they happen, including changes made by the GUI or by a
different client — so a tool can react to a human turning a knob.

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

`OPEN_SYNTH_TAB` is read when the editor is built, so `shoot_tabs.py` starts one
process per page rather than clicking — `PostMessage` does nothing to a JUCE tab bar.
`OPEN_SYNTH_REPORT=1` is the same trick for the import report: it opens the panel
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
different angle. Run them against a started OpenSynth; they write to `reports/`.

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

One caution when measuring, learned the hard way: the **first** offline render
after a parameter change is a transient. `analyze` is byte-identical from the
second render on, but the first reports the zero-crossing rate at exactly half and
spreads the energy across several bands, so a single reading looks like a *wrong*
answer rather than a stale one. Repeated-measurement code has to discard one
render before taking its median.

`bode_defaults.py` reads like a hack and is not. Serum writes only the parameters
that differ from its defaults, so if one extreme of a parameter's range has never
been stored anywhere in the library, that extreme is the default. The script
prints what is never stored, which is how the Bode defaults were recovered with
Serum not installed — the manual's screenshots cannot serve, because their knobs
are not drawn at the defaults either.

Note every tool that talks to a *running* instance shares one trap: a DAW with an
older build of the plugin loaded answers on the control port and identifies
itself as OpenSynth just the same, so a run can silently describe the wrong
binary. Instances launched here are matched by pid (`shoot_ui.launchStandalone`),
`explain_import.py` prints which pid, parameter count and version replied, and
**the host parameter count is the quick fingerprint** — a build missing a newly
added parameter reports one less.

Two ways to fall into it, and both were hit while adding the tenth effect. A tool
that launches and then asks *the newest discovered instance* can land on the card
of a process that has already exited and been replaced. And a tool that only
*connects* — `verify_freq_shifter_live.py` takes `--port` and does not launch
anything itself — will attach to whatever stale card is lying in
`%APPDATA%/OpenSynth/instances` and report `controls 772` for a build that has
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

- `import` can read any file path. That is fine for a loopback-only, single-user
  tool; it would need locking down before this were ever exposed beyond localhost.
- Control writes are per-value, so this drives parameters at UI rates (~tens to
  hundreds of Hz). Audio-rate movement is what the LFOs and the modulation matrix
  are for — use `connect_modulation` to make the engine do that work.
