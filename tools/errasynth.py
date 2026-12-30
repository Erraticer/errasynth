#!/usr/bin/env python3
"""Command line client for ErraSynth's built-in control port.

Talks to a running ErraSynth (Standalone, or a plugin instance inside a DAW) over
127.0.0.1 and lets you read/write any of the synth's ~770 parameters by name,
wire up the modulation matrix, load presets, and play notes to audition changes.

Output is one JSON object per line by default so a script or an AI agent can parse
it without flags; add --human for something readable in a terminal.

Examples
--------
    errasynth.py instances
    errasynth.py info
    errasynth.py list --prefix filter_1
    errasynth.py get filter_1_cutoff
    errasynth.py set filter_1_cutoff 60
    errasynth.py set filter_1_type "24 dB Low Pass"      # enum labels work too
    errasynth.py setmany filter_1_cutoff=60 filter_1_resonance=0.3
    errasynth.py mod connect lfo_1 filter_1_cutoff --amount 0.5
    errasynth.py import "C:/.../Rezz 3.fxp"
    errasynth.py save "C:/.../my pad.vital" --note "brighter than the last one"
    errasynth.py analyze --seconds 2                     # what it actually sounds like
    errasynth.py readout filter_1_cutoff                 # why a control is not moving
    errasynth.py page MATRIX --snapshot matrix.png       # see the editor
    errasynth.py note 60 --duration 1.5
    errasynth.py watch --hz 20 --seconds 5
    errasynth.py listen --out take.wav --seconds 2      # hearing-capable models only

For port or index edits always supply an ID. Copy --port and --instance-id from the same instance.
Unpinned editing requires a single verified instance.

Run it straight out of the repo, no install needed:

    python tools/errasynth.py get filter_1_cutoff
"""

from __future__ import annotations

import argparse
import json
import math
import os
import sys
import time

try:
    import errasynth_client as osx
except ImportError:  # pragma: no cover - allow running from elsewhere
    import os

    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import errasynth_client as osx


def emit(obj, human: bool, human_text: str | None = None):
    if human and human_text is not None:
        print(human_text)
    else:
        print(json.dumps(obj, ensure_ascii=False, sort_keys=True))


def human_param(p: dict) -> str:
    bits = [p.get("display") or p["name"], "=", _fmt(p.get("value"))]
    extra = []
    if "min" in p:
        extra.append("range %s..%s" % (_fmt(p["min"]), _fmt(p["max"])))
    if p.get("units"):
        extra.append(p["units"])
    if p.get("labels"):
        extra.append("labels: " + " | ".join(p["labels"]))
    return "%-38s %s   %s" % (p["name"], " ".join(bits), "  ".join(extra))


def _fmt(v):
    if isinstance(v, float):
        return ("%.6g" % v)
    return str(v)


def _port_exhausted_note() -> str | None:
    """The last line of the synth's own note about having no control port.

    An instance that finds every port in its range taken keeps working and
    writes no card, which looks exactly like "the plugin is broken". The synth
    records why in a file next to the instance cards; quote it while it is still
    recent instead of letting the caller conclude nothing is running.
    """
    log = os.path.join(os.path.dirname(osx.instance_dir()), "control_port_exhausted.log")
    try:
        if time.time() - os.path.getmtime(log) > 3600:
            return None
        with open(log, "r", encoding="utf-8", errors="replace") as fh:
            lines = [ln.strip() for ln in fh if ln.strip()]
    except OSError:
        return None
    return lines[-1] if lines else None


def build_parser() -> argparse.ArgumentParser:
    # The connection/output options are accepted both before and after the
    # subcommand, because argparse alone only honours them in one position and that
    # is exactly the kind of detail a script or an agent gets wrong.
    # SUPPRESS as the default stops the subparser copy from clobbering the value
    # that the top-level parser already stored.
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--port", type=int, default=argparse.SUPPRESS,
                        help="select a port (edits also require --instance-id)")
    common.add_argument("--pid", type=int, default=argparse.SUPPRESS,
                        help="talk to the instance with this process id")
    common.add_argument("--index", type=int, default=argparse.SUPPRESS,
                        help="list position, unstable across launches. Use --port with --instance-id")
    common.add_argument("--instance-id", dest="instanceId", default=argparse.SUPPRESS,
                        help="reject a replacement instance, copy with --port from instances")
    common.add_argument("--human", action="store_true", default=argparse.SUPPRESS,
                        help="print a readable summary instead of JSON")
    common.add_argument("--timeout", type=float, default=argparse.SUPPRESS,
                        help="read timeout in seconds")

    ap = argparse.ArgumentParser(
        prog="errasynth.py",
        parents=[common],
        description="Control a running ErraSynth from the command line.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__,
    )
    sub = ap.add_subparsers(dest="command", required=True)

    p = sub.add_parser("instances", parents=[common], help="list running instances")
    p.add_argument("--clean", action="store_true", help="remove old, unchanged registrations after a connection refusal")

    sub.add_parser("info", parents=[common], help="identity, port, preset, control count")
    sub.add_parser("preset", parents=[common], help="current preset name")
    sub.add_parser("help", parents=[common], help="command reference served by the plugin")

    p = sub.add_parser("list", parents=[common], help="every control with range, units, enum labels and value")
    p.add_argument("--prefix", help="only names starting with this")
    p.add_argument("--names-only", action="store_true", help="just the names")

    p = sub.add_parser("get", parents=[common], help="read one or more controls")
    p.add_argument("names", nargs="*")
    p.add_argument("--check-id", help="read back an applied preview after processing audio. Supply its --port and --instance-id, omit names.")

    p = sub.add_parser("set", parents=[common], help="write one control")
    p.add_argument("name")
    p.add_argument("value", help="a number, or an enum label like '24 dB Low Pass'")

    p = sub.add_parser("setmany", parents=[common], help="write several controls, NAME=VALUE ...")
    p.add_argument("pairs", nargs="+")
    p.add_argument("--dry-run", action="store_true", help="preview changes only. Use NAME=3ms, 2hz, -6db or 0.3s")
    p.add_argument("--strict", action="store_true", help="require strictBatch, validate all before writing")
    p.add_argument("--preset-edit", action="store_true", help="VST3 or standalone instrument sound design, strict without automation points. Read back via get.")

    p = sub.add_parser("apply-preview", parents=[common], help="apply a reviewed setmany --dry-run --preset-edit on the same VST3 or standalone instrument")
    p.add_argument("preview_id", help="single-use previewId, valid up to five minutes")
    p.add_argument("--allow-stopped-audio", action="store_true",
                   help="VST3 only. Use only when the user explicitly wants an edit while processing is stopped. Recheck after audio resumes.")

    p = sub.add_parser("modules", parents=[common], help="installed Faust effects and user rack")
    p.add_argument("action", nargs="?", default="list", choices=["list", "load", "set", "move", "remove", "measure"])
    p.add_argument("--input", choices=["tone", "noise", "note"], help="measure: stepped tone (default), noise or isolated instrument note")
    p.add_argument("--note", type=int, help="measure note: MIDI pitch 0..127")
    p.add_argument("--velocity-midi", type=int, dest="velocityMidi", help="measure note: 1..127")
    p.add_argument("--wav-dir", dest="wavDir", help="optional existing output folder for dry/wet comparison")
    p.add_argument("--key", help="installed key from available (load)")
    p.add_argument("--module-id", type=int, dest="moduleId", help="current runtime ID, not slot or position")
    p.add_argument("--address", help="exact parameter address (set)")
    p.add_argument("--value", type=float, help="native units (set)")
    p.add_argument("--position", type=int, help="new rack position, starting at 1 (move)")

    p = sub.add_parser("performance", parents=[common], help="read callback timings (callbackMeter)")
    p.add_argument("action", nargs="?", default="read", choices=["read", "start", "stop"],
                   help="start resets timings, stop freezes them. Both require --port")

    p = sub.add_parser("reset", parents=[common], help="back to factory defaults")
    p.add_argument("--name")
    p.add_argument("--prefix")

    p = sub.add_parser("mod", parents=[common], help="the modulation matrix")
    p.add_argument("action", choices=["sources", "destinations", "list", "connect", "set", "disconnect"])
    p.add_argument("source", nargs="?")
    p.add_argument("destination", nargs="?")
    p.add_argument("--amount", type=float)
    p.add_argument("--power", type=float)
    p.add_argument("--bipolar", action="store_true", default=None)
    p.add_argument("--no-bipolar", dest="bipolar", action="store_false")
    p.add_argument("--stereo", action="store_true", default=None)
    p.add_argument("--no-stereo", dest="stereo", action="store_false")
    p.add_argument("--bypass", action="store_true", default=None)
    p.add_argument("--no-bypass", dest="bypass", action="store_false")

    p = sub.add_parser("import", parents=[common], help="load a .errasynth / .fxp / .SerumPreset / .vital preset")
    p.add_argument("path")

    p = sub.add_parser("settings", parents=[common],
                       help="read (or set) the editor preferences in settings.json")
    p.add_argument("values", nargs="*", metavar="KEY=VALUE", help="e.g. flagImportGaps=false")

    p = sub.add_parser("note", parents=[common], help="play a note so you can hear the result")
    p.add_argument("number", type=int)
    p.add_argument("--velocity", type=float, default=0.8)
    p.add_argument("--duration", type=float, default=1.0,
                   help="seconds to hold before releasing. The hold is this process's, "
                        "not the protocol's: the wire has no duration, so the note is "
                        "released here when this command finishes or is interrupted "
                        "(0 = leave it down; `allnotesoff` undoes that)")
    p.add_argument("--channel", type=int, default=1)

    sub.add_parser("allnotesoff", parents=[common], help="panic")

    p = sub.add_parser("pattern", parents=[common],
                       help="the piano roll's note pattern: get / set / clear / load / export")
    p.add_argument("action", nargs="?", default="get",
                   choices=["get", "set", "clear", "load", "export"],
                   help="get reads it (default); set replaces it; clear empties it; "
                        "load puts back a string get returned; export writes a .mid")
    p.add_argument("--length", type=int,
                   help="for set: pattern length in --unit (steps 1-1024, ticks 1-24576, "
                        "i.e. up to 64 bars; default 64 steps = 4 bars, or grows to fit "
                        "the last note when omitted)")
    p.add_argument("--swing", type=float, help="for set: 0 = straight, up to 1 = off-beats a half step late")
    p.add_argument("--notes", metavar="JSON",
                   help='for set: a JSON array - [[start,pitch,velocity,length], ...] or '
                        '[{"start":0,"pitch":36,"velocity":1.0,"length":4}, ...]; '
                        'up to 2048 notes per pattern')
    p.add_argument("--unit", choices=["steps", "ticks"], default="steps",
                   help="for set: what --notes and --length count. steps (default) = "
                        "sixteenth notes; ticks = 96 to the quarter note, what `get` "
                        "returns - the only way to place a note between the lines")
    p.add_argument("--data", help="for load: the serialised pattern `get` returned")

    p = sub.add_parser("diagnostics", parents=[common],
                       help="plan, write or open the plugin's diagnostics bundle")
    p.add_argument("action", nargs="?", default="plan", choices=["plan", "collect", "open"],
                   help="plan lists what a bundle would carry and writes nothing (default); "
                        "collect writes the zip; open reveals the log folder")
    p.add_argument("--save-to", help="a folder or a .zip path, for collect (default: the desktop)")
    p.add_argument("--logs-per-family", type=int,
                   help="how many of each trace family to take (default 10; 0 = none)")
    p.add_argument("--no-redact", dest="redact_secrets", action="store_false", default=None,
                   help="ship settings.json with its API keys in the clear")
    p.add_argument("--no-settings", dest="include_settings", action="store_false", default=None,
                   help="leave settings.json out entirely")
    p.add_argument("--no-import-trace", dest="include_import_trace", action="store_false", default=None,
                   help="leave the import breadcrumb out")
    p.add_argument("--instance-cards", dest="include_instance_cards", action="store_true", default=None,
                   help="also take one small json per running instance")
    p.add_argument("--tail-kb", type=int, dest="import_trace_tail_kb", default=None,
                   help="how much of import_trace.log to take (default 512 KB)")

    p = sub.add_parser("watch", parents=[common], help="stream control changes as they happen")
    p.add_argument("--hz", type=float, default=30.0)
    p.add_argument("--seconds", type=float, default=None)
    p.add_argument("--prefix")

    p = sub.add_parser("listen", parents=[common],
                       help="record live audio to a wav (HEARING-CAPABLE MODELS ONLY; a "
                            "text-only model should use analyze instead)")
    p.add_argument("--out", "-o", help="write a standard wav to this path; omit for stats only")
    p.add_argument("--seconds", type=float, default=2.0, help="capture window, 1-30 (default 2)")
    p.add_argument("--hz", type=float, default=20.0, help="pushes per second, 1-60 (default 20)")
    p.add_argument("--channels", type=int, default=2, choices=[1, 2],
                   help="1 = mono mix, 2 = stereo (default 2)")

    p = sub.add_parser("raw", parents=[common], help="send a raw request object, e.g. raw '{\"cmd\":\"ping\"}'")
    p.add_argument("request")

    p = sub.add_parser("save", parents=[common],
                       help="write the live patch to disk (.vital / .errasynth / .fxp)")
    p.add_argument("path")
    p.add_argument("--snapshot", action="store_true", help="back up to a new .errasynth without renaming")
    p.add_argument("--overwrite", action="store_true", help="replace an existing file")
    p.add_argument("--note", help="author note (.errasynth / .vital only - .fxp has no room)")
    p.add_argument("--style", help="preset style (.errasynth / .vital only)")
    p.add_argument("--author")

    p = sub.add_parser("generate", parents=[common],
                       help="ask the sound-generation service for a clip and load it into the sampler "
                            "(slow, and it suspends audio while it renders)")
    p.add_argument("prompt")
    p.add_argument("--seconds", type=float, help="how long the clip should be")
    p.add_argument("--name", help="what to call the sample")
    p.add_argument("--path", help="where to write the wav (default: the generated-audio folder)")
    p.add_argument("--endpoint", help="override the AI page's endpoint; must be on this "
                                      "network (loopback, private address, local name) - put "
                                      "an internet service in SETTINGS instead")
    p.add_argument("--model", help="override the AI page's model")
    p.add_argument("--key", help="override the AI page's key")
    p.add_argument("--protocol", choices=["openai", "seed-audio"])

    p = sub.add_parser("undo", parents=[common], help="undo / redo, or ask what can be undone")
    p.add_argument("action", nargs="?", default="undo", choices=["undo", "redo", "info"])

    p = sub.add_parser("readout", parents=[common],
                       help="why a control is not doing what you set: the raw value, the driven "
                            "one, and the state in between")
    p.add_argument("name")

    p = sub.add_parser("page", parents=[common],
                       help="bring an editor tab forward, optionally writing a png of it")
    p.add_argument("name", metavar="TAB",
                   help="AI, OSC, SAMPLE, FX, MODULES, MATRIX, ROLL, REC, TRANSCRIBE, PRESETS")
    p.add_argument("--snapshot", metavar="PNG", help="write the page to this file")
    p.add_argument("--file", help="hand this file to the page (TRANSCRIBE)")

    p = sub.add_parser("analyze", parents=[common],
                       help="render the patch offline and read back what it actually sounds like")
    p.add_argument("--isolated", action="store_true", help="measure the current synth in a separate engine")
    p.add_argument("--phrase", metavar="JSON_FILE", help="render a phrase request JSON with phrase, optional wavDir and one of keepReference, comparePhrase, routeTrial or patchTrial")
    p.add_argument("path", nargs="?", help="import this preset first, then measure it")
    p.add_argument("--seconds", type=float, default=2.0)
    p.add_argument("--note", type=int, default=60, help="MIDI note to hold (default 60)")
    p.add_argument("--velocity", type=float, default=0.8)

    p = sub.add_parser("export", parents=[common],
                       help="render once and write wav + preset + sidecar: a portable match result")
    p.add_argument("wav", help="where to render the audio; the other two default to this name")
    p.add_argument("--preset", help="default: <wav stem>.vital")
    p.add_argument("--json", dest="json_path", metavar="PATH",
                   help="default: <wav stem>.match.json")
    p.add_argument("--overwrite", action="store_true", help="replace existing files")
    p.add_argument("--seconds", type=float, default=2.0)
    p.add_argument("--note", type=int, default=60)
    p.add_argument("--velocity", type=float, default=0.8)

    p = sub.add_parser("library", parents=[common],
                       help="the four on-disk libraries, and loading a wavetable from a script")
    p.add_argument("action", nargs="?", default="list",
                   choices=["list", "wavetables", "wavetable_load", "wavetable_save",
                            "preset_read"],
                   help="list walks folders (default); wavetables lists tables as library-relative "
                        "paths; wavetable_load reads one into a slot; wavetable_save writes a slot "
                        "out as .errawt; preset_read summarises a foreign preset")
    p.add_argument("--library", default="errasynth",
                   choices=["errasynth", "serum", "serum2", "vital"])
    p.add_argument("--path", help="folder or file, relative to the library root")
    p.add_argument("--slot", type=int, help="oscillator slot 0-2 (default 0)")
    p.add_argument("--name", help="for wavetable_save: the table's name")

    p = sub.add_parser("sample", parents=[common],
                       help="measure one audio file, or cut it into a playable zone kit")
    p.add_argument("action", nargs="?", default="info",
                   choices=["info", "roots", "zones", "slice", "selftest"],
                   help="info measures it (default); roots lists the sample folders; zones reads "
                        "the zone table back; slice cuts a kit; selftest runs the analyser's cases")
    p.add_argument("path", nargs="?", help="for info / slice: the audio file")
    p.add_argument("--first-key", type=int, help="slice: first key (default 36 = C1)")
    p.add_argument("--max-keys", type=int, help="slice: at most this many keys (default 64)")
    p.add_argument("--sensitivity", type=float, help="slice: onset sensitivity (default 0.4)")
    p.add_argument("--force", action="store_true", default=None,
                   help="slice: cut even when the guard refuses")
    p.add_argument("--no-one-per-sound", dest="one_per_sound", action="store_false", default=None,
                   help="slice: one key per hit instead of one per sound")
    p.add_argument("--sound-merge-db", type=float,
                   help="slice: hits within this of each other count as one sound (default 4.5)")

    p = sub.add_parser("transcribe", parents=[common],
                       help="transcribe an audio file onto the piano roll (slow: decodes the file)")
    p.add_argument("path")
    p.add_argument("--bpm", type=float, help="grid tempo; omit to let the decoder decide")
    p.add_argument("--max-seconds", type=float, help="cap on source seconds decoded")
    p.add_argument("--start-seconds", type=float, help="where the read window starts")
    p.add_argument("--clear", action="store_true", default=None,
                   help="replace the roll first (the server's default)")
    p.add_argument("--no-clear", dest="clear", action="store_false", default=None,
                   help="add to the roll instead of replacing it")
    p.add_argument("--merge-harmonics", action="store_true", default=None,
                   help="decoder override: fold harmonics into one note")
    p.add_argument("--require-onset", action="store_true", default=None,
                   help="decoder override: only notes with an onset")
    p.add_argument("--frame-threshold", type=float, help="decoder override")
    p.add_argument("--onset-threshold", type=float, help="decoder override")

    p = sub.add_parser("skin", parents=[common], help="the editor's colour slots and its shape")
    p.add_argument("action", nargs="?", default="list",
                   choices=["list", "set", "style", "load", "save", "reset"],
                   help="list shows every slot (default); set writes colour slots; style shows or "
                        "writes the shape block; load wears a skin; save writes one out")
    p.add_argument("pairs", nargs="*", metavar="NAME=VALUE",
                   help="for set: slot=colour ('#aarrggbb', '#rrggbb' or [r,g,b]); "
                        "for style: shape=flat, radius=6, light=#ff202020 ...")
    p.add_argument("--name", help="for load / save: which skin, or what to call the written one")

    return ap


def _inspect_only(args):
    if args.command in ("info", "help", "preset", "list", "get", "watch", "readout"):
        return True
    if args.command == "skin" and args.action == "style":
        return not args.pairs
    return getattr(args, "action", None) in {
        "modules": ("list",), "performance": ("read",), "undo": ("info",),
        "pattern": ("get",), "mod": ("list", "sources", "destinations"),
        "skin": ("list",), "library": ("list", "wavetables"),
    }.get(args.command, ())


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)

    # common options may have been given before or after the subcommand
    args.port = getattr(args, "port", None)
    args.pid = getattr(args, "pid", None)
    args.index = getattr(args, "index", None)
    args.instanceId = getattr(args, "instanceId", None)
    # The MCP server has always honoured these; the CLI not doing the same meant
    # one env block pinned one surface and left the other on the newest instance.
    if args.port is None and args.pid is None and args.index is None:
        if os.environ.get("ERRA_SYNTH_PORT"):
            args.port = int(os.environ["ERRA_SYNTH_PORT"])
        elif os.environ.get("ERRA_SYNTH_PID"):
            args.pid = int(os.environ["ERRA_SYNTH_PID"])
    args.human = getattr(args, "human", False)
    args.timeout = getattr(args, "timeout", 20.0)

    if args.command == "instances":
        live = osx.discover(clean_stale=args.clean)
        stale = [] if args.clean else osx.stale_cards()
        if args.human:
            if not live:
                print("no running ErraSynth instance (looked in %s)" % osx.instance_dir())
                why = _port_exhausted_note()
                if why:
                    print("  a recent instance could not get a control port:\n    " + why)
            for i in live:
                print("  pid %-7s port %-6s %s %s preset %s id %s" % (
                    i.pid, i.port, i.info.get("pluginKind", ""), i.info.get("version", ""),
                    i.info.get("preset", "?"), i.info.get("instanceId") or "read-only"))
            if stale:
                print("  (%d unconfirmed card(s). --clean only removes old registrations after a connection refusal.)"
                      % len(stale))
            return 0
        payload = [{"pid": i.pid, "port": i.port, **i.info} for i in live]
        if stale:
            payload = {"instances": payload, "staleCards": len(stale)}
        emit(payload, False)
        return 0

    try:
        if sum(x is not None for x in (args.port, args.pid, args.index)) > 1:
            raise osx.ErraSynthError("Choose only one of --port, --pid or --index", "BAD_ARGUMENT")
        if args.command == "get":
            if args.check_id is None and not args.names:
                raise osx.ErraSynthError("Pass a control name or --check-id.", "BAD_ARGUMENT")
            if args.check_id is not None and (args.names or not args.port or not args.instanceId):
                raise osx.ErraSynthError("Use --check-id with the original --port and --instance-id only.", "BAD_ARGUMENT")
        if _inspect_only(args) and args.instanceId is None:
            client = osx.connect(port=args.port, pid=args.pid, index=args.index or 0)
        else:
            client = osx.edit_client(port=args.port, pid=args.pid, index=args.index, expected=args.instanceId)
        if args.command == "modules" and args.action != "list" and (not args.port or not args.instanceId):
            raise osx.ErraSynthError("Pin --port and --instance-id from modules list to target the rack", "BAD_ARGUMENT")
        if args.command == "performance" and args.action != "read" and not args.port:
            raise osx.ErraSynthError("Pin the target with --port before starting or stopping measurement", "BAD_ARGUMENT")
    except osx.ErraSynthError as e:
        emit(e.as_dict(), args.human, e.as_text())
        return 2

    try:
        if args.command == "info":
            r = client.hello()
            caps = r.get("capabilities", {})
            guide = {}
            if caps.get("strictBatch"):
                guide["batch"] = "setmany --strict NAME=VALUE ..."
            if caps.get("presetEdit"):
                guide["presetEdit"] = "Use --preset-edit for sound design. Host automation can change values. Read back via get."
            if caps.get("applyParameterPreview"):
                guide["preview"] = "Use setmany --dry-run --preset-edit, review changes, then apply-preview PREVIEW_ID on this instance."
            if caps.get("previewAudioGuard"):
                guide["previewAudioGuard"] = "PREVIEW_NEEDS_AUDIO made no change. Resume processing and ask again. Only use --allow-stopped-audio with explicit permission to edit while processing is stopped."
            if caps.get("parameterReadback"):
                guide["readback"] = "Let host audio run. Use get --check-id CHECK_ID with the same port and instance ID before saving."
            if caps.get("moduleMeasure"):
                guide["moduleMeasure"] = "modules measure --module-id ID --input tone --port %d --instance-id ID" % client.port
            if caps.get("moduleRack"):
                guide["modules"] = "modules list --port %d, write with --port and --instance-id" % client.port
            if caps.get("callbackMeter"):
                guide["performance"] = "performance --port %d (start/stop also require --instance-id ID)" % client.port
            if caps.get("oscillators") is False:
                guide["effect"] = "FX: readout effect_chain_order (use audio from the host)"
            r["cli"] = guide
            emit(r, args.human, "ErraSynth %s   pid %s   port %s   preset %s   %s controls"
                 % (r.get("version"), r.get("pid"), r.get("port"), r.get("preset"), r.get("controls")) + "".join("\n" + v for v in guide.values()))

        elif args.command == "help":
            r = client.call(cmd="help")
            emit(r, args.human, "\n".join(
                "  %-10s %-46s %s" % (c["cmd"], c.get("args", ""), c.get("does", "")) for c in r["commands"]))

        elif args.command == "preset":
            r = {"ok": True, "preset": client.preset()}
            emit(r, args.human, r["preset"])

        elif args.command == "settings":
            values = {}
            for item in args.values:
                key, sep, raw = item.partition("=")
                if not sep:
                    print(json.dumps({"ok": False, "error": "expected KEY=VALUE, got %s" % item}))
                    return 2
                values[key] = raw.strip().lower() in ("1", "true", "yes", "on")
            r = client.settings(**values)
            emit(r, args.human, "\n".join("%-18s %s" % (k, v)
                                          for k, v in sorted(r.items()) if k != "ok"))

        elif args.command == "diagnostics":
            # The CLI's flag names are snake_case; the port's are camelCase. The
            # mapping is written out rather than derived, so a renamed option
            # cannot silently stop being set.
            options = {}
            for flag, port_key in (("logs_per_family", "logsPerFamily"),
                                   ("include_import_trace", "includeImportTrace"),
                                   ("include_settings", "includeSettings"),
                                   ("redact_secrets", "redactSecrets"),
                                   ("include_instance_cards", "includeInstanceCards"),
                                   ("import_trace_tail_kb", "importTraceTailKb")):
                value = getattr(args, flag, None)
                if value is not None:
                    options[port_key] = value

            save_to = args.save_to
            if args.action == "collect" and not save_to:
                home = os.path.expanduser("~")
                desktop = os.path.join(home, "Desktop")
                save_to = desktop if os.path.isdir(desktop) else home

            r = client.diagnostics(action=args.action, save_to=save_to, options=options or None)

            if args.human and args.action == "plan":
                lines = ["  %-34s %s" % (e["storedName"], e["note"]) for e in r.get("entries", [])]
                lines.append("")
                lines.append("  %d entries, %s%s"
                             % (r.get("entriesTotal", 0), r.get("total", {}).get("human", "?"),
                                "" if not r.get("entriesOmitted")
                                else "   (+%d not listed)" % r["entriesOmitted"]))
                would = r.get("rotation", {}).get("wouldRemove", 0)
                if would:
                    lines.append("  writing it would also tidy %d old log file(s)" % would)
                emit(r, True, "\n".join(lines))
            elif args.human:
                emit(r, True, "%s   (%s entries, %s on disk)"
                     % (r.get("path") or r.get("directory") or "?",
                        r.get("entriesTotal", "?"), r.get("onDiskHuman", "?")))
            else:
                emit(r, False)

        elif args.command == "list":
            params = client.schema(args.prefix)
            if args.names_only:
                names = [p["name"] for p in params]
                emit({"ok": True, "count": len(names), "names": names},
                     args.human, "\n".join(names))
            else:
                emit({"ok": True, "count": len(params), "params": params},
                     args.human, "\n".join(human_param(p) for p in params))

        elif args.command == "get":
            if args.check_id is not None:
                r = client.check_parameter_edit(args.check_id)
                emit(r, args.human, json.dumps(r, indent=2, ensure_ascii=False))
            elif len(args.names) == 1:
                r = client.raw({"cmd": "get", "name": args.names[0]})
                if not r.get("ok"):
                    # Same shape as the exception path: a code, and a one-line
                    # message only when a human asked for one.
                    r.setdefault("code", osx.classify(r.get("error", "")))
                    emit(r, args.human, "error: " + r.get("error", "?"))
                    return 3
                emit(r, args.human, human_param(r))
            else:
                values = client.get_many(args.names)
                emit({"ok": True, "values": values}, args.human,
                     "\n".join("%-38s %s" % (k, _fmt(v)) for k, v in values.items()))

        elif args.command == "set":
            value = args.value
            try:
                value = float(value)
            except ValueError:
                pass                      # an enum label, the server will resolve it
            r = client.raw({"cmd": "set", "name": args.name, "value": value})
            if not r.get("ok"):
                r.setdefault("code", osx.classify(r.get("error", "")))
                emit(r, args.human, "error: " + r.get("error", "?"))
                return 3
            emit(r, args.human, "%s = %s" % (r["name"], _fmt(r["value"])))

        elif args.command == "apply-preview":
            r = client.apply_parameter_preview(args.preview_id, allow_stopped_audio=args.allow_stopped_audio)
            emit(r, args.human, json.dumps(r, indent=2, ensure_ascii=False))

        elif args.command == "setmany":
            values = {}
            for pair in args.pairs:
                name, sep, raw = pair.partition("=")
                if not sep or not name.strip() or not raw.strip() or (name in values):
                    raise osx.ErraSynthError("Expected distinct NAME=VALUE pairs, got %r" % pair, "BAD_ARGUMENT")
                try:
                    value = float(raw)
                except ValueError:
                    value = raw
                    for unit in ("ms", "hz", "db", "s"):
                        if raw.lower().endswith(unit):
                            try:
                                amount = float(raw[:-len(unit)])
                            except ValueError:
                                continue  # enum labels may also end in s
                            if not math.isfinite(amount):
                                raise osx.ErraSynthError("Expected a finite value for " + name, "BAD_ARGUMENT")
                            value = {unit: amount}
                            break
                else:
                    if not math.isfinite(value):
                        raise osx.ErraSynthError("Expected a finite value for " + name, "BAD_ARGUMENT")
                values[name] = value
            r = client.batch_reply(values, strict=args.strict, dry_run=args.dry_run,
                                   preset_edit=args.preset_edit)
            if args.dry_run:
                emit(r, args.human, json.dumps(r, indent=2, ensure_ascii=False))
                if not r.get("valid"):
                    return 3
            else:
                emit(r, args.human, ", ".join("%s = %s" % (k, _fmt(v)) for k, v in r["applied"].items()))

        elif args.command == "modules":
            fields = {k: v for k, v in vars(args).items()
                      if k in ("instanceId", "key", "moduleId", "address", "value", "position", "input", "note", "velocityMidi", "wavDir") and v is not None}
            r = client.modules(args.action, **fields)
            emit(r, args.human, json.dumps(r, indent=2, ensure_ascii=False))

        elif args.command == "performance":
            r = client.performance(args.action)
            emit(r, args.human, json.dumps(r, indent=2))

        elif args.command == "reset":
            count = client.reset(args.name, args.prefix)
            emit({"ok": True, "reset": count}, args.human, "reset %d control(s)" % count)

        elif args.command == "mod":
            if args.action == "sources":
                sources = client.mod_sources()
                emit({"ok": True, "sources": sources}, args.human, "\n".join(sources))
            elif args.action == "destinations":
                d = client.mod_destinations()
                emit({"ok": True, **d}, args.human,
                     "mono (%d):\n  %s\n\npoly (%d):\n  %s"
                     % (len(d["mono"]), ", ".join(d["mono"]),
                        len(d["poly"]), ", ".join(d["poly"])))
            elif args.action == "list":
                conns = client.mod_list()
                emit({"ok": True, "connections": conns}, args.human,
                     "\n".join("  %-22s -> %-30s amount %-8s %s"
                               % (c["source"], c["destination"], _fmt(c["amount"]),
                                  "active" if c["active"] else "")
                               for c in conns) or "  (no modulation wired up)")
            elif args.action == "connect":
                if not args.source or not args.destination:
                    print(json.dumps({"ok": False, "error": "connect needs SOURCE and DESTINATION"}))
                    return 2
                r = client.mod_connect(args.source, args.destination, args.amount,
                                       args.bipolar, args.stereo)
                emit(r, args.human, "%s -> %s  slot %s" % (r["source"], r["destination"], r["index"]))
            elif args.action == "set":
                fields = {k: v for k, v in (("amount", args.amount), ("power", args.power),
                                            ("bipolar", args.bipolar), ("stereo", args.stereo),
                                            ("bypass", args.bypass)) if v is not None}
                if not fields:
                    print(json.dumps({"ok": False, "error": "nothing to set"}))
                    return 2
                r = client.mod_set(args.source, args.destination, **fields)
                emit(r, args.human, "slot %s: %s" % (r["index"], json.dumps(r["changed"])))
            elif args.action == "disconnect":
                r = client.mod_disconnect(args.source, args.destination)
                emit(r, args.human, "%s -> %s disconnected" % (r["source"], r["destination"]))

        elif args.command == "import":
            r = client.raw({"cmd": "import", "path": args.path})
            emit(r, args.human, ("%s  %s" % (r.get("file"), r.get("message"))) if r.get("ok")
                 else "error: " + r.get("error", "?"))
            if not r.get("ok"):
                return 3

        elif args.command == "note":
            r = client.note_on(args.number, args.velocity, args.channel)
            #  The hold happens here, not in the plugin - `note` has no duration
            #  field. That makes releasing it this process's job, including when
            #  Ctrl-C lands in the middle of the sleep: otherwise the note stays
            #  down and the synth looks hung on any patch with a long release.
            try:
                if args.duration > 0:
                    time.sleep(args.duration)
            finally:
                if args.duration > 0:
                    try:
                        client.note_off(args.number, args.channel)
                    except Exception:
                        pass
            emit(r, args.human, "note %d on (velocity %.2f)%s"
                 % (args.number, args.velocity, "" if args.duration <= 0 else ", held %.2fs" % args.duration))

        elif args.command == "allnotesoff":
            r = client.all_notes_off()
            emit(r, args.human, "all notes off")

        elif args.command == "pattern":
            # Both reads print steps and ticks: steps are what a person aims a
            # click at, ticks are what the data holds and what a set needs to
            # place something between the lines.
            if args.action == "get":
                r = client.pattern_get()
                emit(r, args.human, "pattern: %d note(s), %.2f steps (%d ticks), swing %.0f%%"
                     % (r["count"], r["lengthSteps"], r["lengthTicks"], r["swing"] * 100.0))

            elif args.action == "clear":
                r = client.pattern_clear()
                emit(r, args.human, "pattern cleared")

            elif args.action == "export":
                r = client.pattern_export()
                emit(r, args.human, "wrote %s (%s bytes)" % (r["file"], r["bytes"]))

            elif args.action == "load":
                if not args.data:
                    print(json.dumps({"ok": False, "error": "load needs --data"}))
                    return 2
                r = client.pattern_load(args.data)
                emit(r, args.human, "pattern loaded: %d note(s)" % r["count"])

            else:                                   # set
                notes = None
                if args.notes:
                    try:
                        notes = json.loads(args.notes)
                    except json.JSONDecodeError as e:
                        print(json.dumps({"ok": False, "error": "bad --notes JSON: %s" % e}))
                        return 2
                    if not isinstance(notes, list):
                        print(json.dumps({"ok": False, "error": "--notes must be a JSON array"}))
                        return 2
                r = client.pattern_set(notes=notes, length=args.length, swing=args.swing,
                                       units=args.unit)
                emit(r, args.human, "pattern set: %d note(s), %.2f steps (%d ticks), swing %.0f%%"
                     % (r["count"], r["lengthSteps"], r["lengthTicks"], r["swing"] * 100.0))

        elif args.command == "watch":
            for event in client.watch(args.seconds, args.hz, args.prefix):
                if args.human:
                    if "preset" in event:
                        print("preset -> %s" % event["preset"])
                    for k, v in event.get("values", {}).items():
                        print("  %-38s %s" % (k, _fmt(v)))
                else:
                    print(json.dumps(event, ensure_ascii=False, sort_keys=True))

        elif args.command == "listen":
            if args.out:
                r = client.listen_to_wav(args.out, seconds=args.seconds,
                                         channels=args.channels, hz=args.hz)
                extra = "  (%d dropped)" % r["dropped"] if r.get("dropped") else ""
                emit(r, args.human,
                     "recorded %ss  %s Hz  %s ch  %s frames%s  ->  %s"
                     % (r["seconds"], r["sampleRate"], r["channels"], r["frames"],
                        extra, r["wav"]))
            else:
                reply = None
                stats = {"ok": True, "frames": 0, "events": 0, "dropped": 0,
                         "sampleRate": 0, "channels": 0, "seconds": 0.0, "reason": None}
                for event in client.listen(seconds=args.seconds, hz=args.hz,
                                           channels=args.channels):
                    if "event" not in event:
                        reply = event
                        if not event.get("ok", False):
                            message = event.get("error") or "listen failed"
                            raise osx.ErraSynthError(
                                message, event.get("code") or osx.classify(message))
                        stats["sampleRate"] = int(event.get("sampleRate") or 0)
                        stats["channels"] = int(event.get("channels") or args.channels)
                    elif event.get("event") == "audio":
                        stats["events"] += 1
                        stats["frames"] += int(event.get("frames") or 0)
                        stats["dropped"] += int(event.get("dropped") or 0)
                    elif event.get("event") == "audio_end":
                        stats["reason"] = event.get("reason")
                        break
                if stats["sampleRate"]:
                    stats["seconds"] = round(stats["frames"] / stats["sampleRate"], 3)
                emit(stats, args.human,
                     "captured %ss  %s Hz  %s ch  %s frames  %s events%s"
                     % (stats["seconds"], stats["sampleRate"], stats["channels"],
                        stats["frames"], stats["events"],
                        "  (%d dropped)" % stats["dropped"] if stats["dropped"] else ""))

        elif args.command == "save":
            r = client.save_preset(args.path, overwrite=args.overwrite, note=args.note,
                                   style=args.style, author=args.author, snapshot=args.snapshot)
            if not r.get("ok"):
                emit(r, args.human, "error: " + (r.get("error") or "save failed"))
                return 3
            emit(r, args.human, "saved  %s" % (r.get("file") or args.path))

        elif args.command == "generate":
            # The one slow call: say so before the wait, on stderr, so a pipe
            # still sees exactly one JSON object on stdout.
            if not args.human:
                print("rendering - this takes tens of seconds and suspends audio",
                      file=sys.stderr, flush=True)
            r = client.generate(args.prompt, seconds=args.seconds, name=args.name, path=args.path,
                                endpoint=args.endpoint, model=args.model, key=args.key,
                                protocol=args.protocol)
            if not r.get("ok"):
                emit(r, True, "error: %s (httpStatus=%s)"
                     % (r.get("error") or r.get("message") or "generation failed",
                        r.get("httpStatus")))
                return 3
            emit(r, args.human, "generated  %s" % (r.get("file") or r.get("name") or "?"))

        elif args.command == "undo":
            r = client.undo(args.action)
            if args.human:
                if args.action == "info":
                    print("undo depth %s   position %s   can undo: %s   can redo: %s"
                          % (r.get("depth"), r.get("position"),
                             r.get("canUndo"), r.get("canRedo")))
                else:
                    print("%s: %s" % (args.action, "done" if r.get("changed") else "nothing to do"))
            else:
                emit(r, False)

        elif args.command == "readout":
            r = client.readout(args.name)
            if args.human:
                print("%s\n  raw    %s\n  driven %s\n  state  %s"
                      % (args.name, _fmt(r.get("raw")), _fmt(r.get("driven")),
                         r.get("state", "?")))
                for key in ("unisonVoices", "chorusPairs", "sourceFrame", "sourceFrameUnavailable", "effectChain"):
                    if key in r:
                        print("  %s  %s" % (key, json.dumps(r[key], ensure_ascii=False)))
            else:
                emit(r, False)

        elif args.command == "page":
            r = client.page(args.name, args.snapshot, args.file)
            emit(r, args.human, "page %s%s" % (r.get("page", args.name),
                                              "  -> " + r["snapshot"] if r.get("snapshot") else ""))

        elif args.command == "analyze":
            if args.phrase:
                import agent_feedback
                if args.path or (args.seconds, args.note, args.velocity) != (2.0, 60, .8):
                    raise osx.ErraSynthError("Use --phrase without single-note options or preset", "BAD_ARGUMENT")
                try:
                    with open(args.phrase, encoding="utf-8-sig") as f:
                        payload = json.load(f)
                except (ValueError, OSError) as error:
                    raise osx.ErraSynthError(str(error), "BAD_ARGUMENT") from error
                if not isinstance(payload, dict) or "phrase" not in payload or "instance" in payload:
                    raise osx.ErraSynthError("Expected a phrase request, select the instance with --port", "BAD_ARGUMENT")
                emit(agent_feedback.render_phrase(client, payload), args.human)
                return 0
            if args.path and not os.path.isfile(args.path):
                if args.human:
                    print("error: no such file: %s" % args.path)
                else:
                    print(json.dumps({"ok": False, "code": "NOT_FOUND",
                                      "error": "no such file: %s" % args.path}))
                return 3
            r = client.analyze(args.path, args.seconds, args.note, args.velocity, isolated=args.isolated)
            if not r.get("ok"):
                emit(r, args.human, "error: " + (r.get("error") or "analysis failed"))
                return 3
            if args.human:
                print("level %s dB   peak %s dB   crest %s   centroid %s Hz   width %s dB"
                      % (_fmt(r.get("rmsDb")), _fmt(r.get("peakDb")), _fmt(r.get("crest")),
                         _fmt(r.get("centroidHz")), _fmt(r.get("sideToMidDb"))))
                print("  bands dB  " + "  ".join(_fmt(b) for b in r.get("bandsDb", [])))
                print("  fingerprint %s" % r.get("fingerprint", "?"))
            else:
                emit(r, False)

        elif args.command == "export":
            r = client.export(args.wav, preset=args.preset, json_path=args.json_path,
                              overwrite=args.overwrite, seconds=args.seconds,
                              note=args.note, velocity=args.velocity)
            if args.human:
                e = r.get("export") or {}
                print("wav     %s" % e.get("wav"))
                print("preset  %s" % (e.get("preset") or "(not saved)"))
                print("json    %s" % e.get("json"))
                print("level %s dB   centroid %s Hz   fingerprint %s"
                      % (_fmt(r.get("rmsDb")), _fmt(r.get("centroidHz")), r.get("fingerprint", "?")))
            else:
                emit(r, False)
            if not r.get("ok"):
                return 3

        elif args.command == "library":
            r = client.library(args.action, library=args.library, path=args.path,
                               slot=args.slot, name=args.name)
            if args.human:
                if args.action == "list":
                    print("%s   %s" % (r.get("library"), r.get("root", "")))
                    for d in r.get("dirs", []):
                        print("  [dir]      %s" % d)
                    for f in r.get("files", []):
                        print("  %9s  %s" % (f.get("bytes"), f.get("name")))
                elif args.action == "wavetables":
                    print("%s: %d table(s)" % (r.get("library"), r.get("count", 0)))
                    for t in r.get("tables", []):
                        print("  " + t)
                elif args.action == "wavetable_load":
                    print("loaded %s into slot %s"
                          % (r.get("name") or r.get("file"), r.get("slot")))
                elif args.action == "wavetable_save":
                    print("saved %s   slot %s\n  rel %s"
                          % (r.get("name"), r.get("slot"), r.get("rel")))
                else:
                    print(json.dumps(r, indent=2, ensure_ascii=False))
            else:
                emit(r, False)

        elif args.command == "sample":
            if args.action in ("info", "slice"):
                if not args.path:
                    if args.human:
                        print("error: %s needs a path" % args.action)
                    else:
                        print(json.dumps({"ok": False, "code": "BAD_ARGUMENT",
                                          "error": "%s needs a path" % args.action}))
                    return 2
                if not os.path.isfile(args.path):
                    if args.human:
                        print("error: no such file: %s" % args.path)
                    else:
                        print(json.dumps({"ok": False, "code": "NOT_FOUND",
                                          "error": "no such file: %s" % args.path}))
                    return 3

            r = client.sample(args.action, path=args.path, first_key=args.first_key,
                              max_keys=args.max_keys, sensitivity=args.sensitivity,
                              force=args.force, one_per_sound=args.one_per_sound,
                              sound_merge_db=args.sound_merge_db)
            if args.human:
                if args.action == "info":
                    s = r.get("sample") or r
                    print("length %.3f s   rate %s   channels %s   level %s dB   peak %s dB"
                          % (s.get("durationSeconds") or 0.0, s.get("sampleRate"),
                             s.get("channels"), _fmt(s.get("rmsDb")), _fmt(s.get("peakDb"))))
                    print("f0 %s Hz   midi %s   periodicity %s   attack %s ms   centroid %s Hz"
                          % (_fmt(s.get("f0Hz")), s.get("midiNote"), _fmt(s.get("periodicity")),
                             _fmt(s.get("attackMs")), _fmt(s.get("centroidHz"))))
                    if s.get("notes"):
                        print("  " + s["notes"])
                elif args.action == "roots":
                    for row in r.get("roots", []):
                        print("  %-12s %6s files   %s"
                              % (row.get("name"), row.get("files"), row.get("dir")))
                    print("  generated  %s" % r.get("generatedDir", "?"))
                elif args.action == "zones":
                    print("%d zone(s)   bankVersion %s   sampleVersion %s"
                          % (r.get("count", 0), r.get("bankVersion"), r.get("sampleVersion")))
                    for z in r.get("zones", []):
                        print("  %3d  %-24s %s-%s  root %s  gain %s"
                              % (z.get("index"), (z.get("name") or "")[:24],
                                 z.get("low"), z.get("high"), z.get("root"), _fmt(z.get("gain"))))
                elif args.action == "slice":
                    print("%d piece(s)  keys %s-%s  onsets %s  dropped %s  %.0f ms"
                          % (r.get("pieces", 0), r.get("firstKey"), r.get("lastKey"),
                             r.get("onsetsFound"), r.get("droppedOver"),
                             r.get("milliseconds") or 0))
                    if r.get("detail"):
                        print("  " + r["detail"])
                else:
                    print(json.dumps(r, indent=2, ensure_ascii=False))
            else:
                emit(r, False)

        elif args.command == "transcribe":
            if not os.path.isfile(args.path):
                if args.human:
                    print("error: no such file: %s" % args.path)
                else:
                    print(json.dumps({"ok": False, "code": "NOT_FOUND",
                                      "error": "no such file: %s" % args.path}))
                return 3
            r = client.transcribe(args.path, bpm=args.bpm, max_seconds=args.max_seconds,
                                  start_seconds=args.start_seconds,
                                  merge_harmonics=args.merge_harmonics,
                                  require_onset=args.require_onset,
                                  frame_threshold=args.frame_threshold,
                                  onset_threshold=args.onset_threshold,
                                  clear=args.clear)
            if args.human:
                print("%d note(s)  %s  bpm %s  %d ticks  %s"
                      % (r.get("notes", 0), r.get("range", "-"), _fmt(r.get("bpm")),
                         r.get("lengthTicks", 0),
                         "(replaced)" if r.get("cleared") else "(added)"))
                if r.get("droppedOver") or r.get("droppedFull"):
                    print("  dropped: %s past the end, %s no room"
                          % (r.get("droppedOver"), r.get("droppedFull")))
                for n in r.get("preview", [])[:8]:
                    print("  %s  pitch %s  start %s  len %s  vel %.2f"
                          % (n.get("note"), n.get("pitch"), n.get("start"),
                             n.get("length"), n.get("velocity") or 0.0))
            else:
                emit(r, False)

        elif args.command == "skin":
            pairs = {}
            for item in args.pairs:
                key, sep, value = item.partition("=")
                if not sep:
                    print(json.dumps({"ok": False, "code": "BAD_ARGUMENT",
                                      "error": "expected NAME=VALUE, got %s" % item}))
                    return 2
                pairs[key] = value

            if args.action == "set":
                if not pairs:
                    print(json.dumps({"ok": False, "code": "BAD_ARGUMENT",
                                      "error": "set needs NAME=VALUE ..."}))
                    return 2
                # One slot is `set`; several is `setMany`, which applies them in
                # a single pass so the editor does not repaint between writes.
                r = (client.skin("set", name=next(iter(pairs)), value=next(iter(pairs.values())))
                     if len(pairs) == 1 else client.skin("setMany", values=pairs))
            elif args.action == "style":
                r = client.skin("setStyle", **pairs) if pairs else client.skin("style")
            elif args.action in ("load", "save"):
                if not args.name:
                    print(json.dumps({"ok": False, "code": "BAD_ARGUMENT",
                                      "error": "%s needs --name" % args.action}))
                    return 2
                r = client.skin(args.action, name=args.name)
            else:
                r = client.skin(args.action)

            if args.human and args.action in ("list", "get", "style"):
                print(json.dumps(r, indent=2, ensure_ascii=False))
            else:
                emit(r, args.human, "%s: %s" % (args.action, "ok" if r.get("ok") else "failed"))

        elif args.command == "raw":
            request = json.loads(args.request)
            r = client.raw(request)
            emit(r, args.human, json.dumps(r, indent=2, ensure_ascii=False))
            if not r.get("ok"):
                return 3

    except osx.ErraSynthError as e:
        emit(e.as_dict(), args.human, e.as_text())
        return 3
    except (ConnectionError, OSError) as e:
        print(json.dumps({"ok": False, "error": "lost the connection to port %s: %s" % (client.port, e)}))
        return 4

    return 0


if __name__ == "__main__":
    sys.exit(main())
