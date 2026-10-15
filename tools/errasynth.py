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
    errasynth.py note 60 --duration 1.5
    errasynth.py watch --hz 20 --seconds 5

Run it straight out of the repo, no install needed:

    python tools/errasynth.py get filter_1_cutoff
"""

from __future__ import annotations

import argparse
import json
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


def build_parser() -> argparse.ArgumentParser:
    # The connection/output options are accepted both before and after the
    # subcommand, because argparse alone only honours them in one position and that
    # is exactly the kind of detail a script or an agent gets wrong.
    # SUPPRESS as the default stops the subparser copy from clobbering the value
    # that the top-level parser already stored.
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--port", type=int, default=argparse.SUPPRESS,
                        help="talk to this port instead of discovering")
    common.add_argument("--pid", type=int, default=argparse.SUPPRESS,
                        help="talk to the instance with this process id")
    common.add_argument("--index", type=int, default=argparse.SUPPRESS,
                        help="which instance when several run (newest first)")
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
    p.add_argument("--clean", action="store_true", help="also delete discovery files of dead instances")

    sub.add_parser("info", parents=[common], help="identity, port, preset, control count")
    sub.add_parser("preset", parents=[common], help="current preset name")
    sub.add_parser("help", parents=[common], help="command reference served by the plugin")

    p = sub.add_parser("list", parents=[common], help="every control with range, units, enum labels and value")
    p.add_argument("--prefix", help="only names starting with this")
    p.add_argument("--names-only", action="store_true", help="just the names")

    p = sub.add_parser("get", parents=[common], help="read one or more controls")
    p.add_argument("names", nargs="+")

    p = sub.add_parser("set", parents=[common], help="write one control")
    p.add_argument("name")
    p.add_argument("value", help="a number, or an enum label like '24 dB Low Pass'")

    p = sub.add_parser("setmany", parents=[common], help="write several controls, NAME=VALUE ...")
    p.add_argument("pairs", nargs="+")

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

    p = sub.add_parser("import", parents=[common], help="load a .fxp / .SerumPreset / .vital preset")
    p.add_argument("path")

    p = sub.add_parser("settings", parents=[common],
                       help="read (or set) the editor preferences in settings.json")
    p.add_argument("values", nargs="*", metavar="KEY=VALUE", help="e.g. flagImportGaps=false")

    p = sub.add_parser("note", parents=[common], help="play a note so you can hear the result")
    p.add_argument("number", type=int)
    p.add_argument("--velocity", type=float, default=0.8)
    p.add_argument("--duration", type=float, default=1.0, help="seconds to hold (0 = leave it on)")
    p.add_argument("--channel", type=int, default=1)

    sub.add_parser("allnotesoff", parents=[common], help="panic")

    p = sub.add_parser("pattern", parents=[common],
                       help="the piano roll's note pattern: get / set / clear / load / export")
    p.add_argument("action", nargs="?", default="get",
                   choices=["get", "set", "clear", "load", "export"],
                   help="get reads it (default); set replaces it; clear empties it; "
                        "load puts back a string get returned; export writes a .mid")
    p.add_argument("--length", type=int,
                   help="for set: pattern length in --unit (steps 1-32, ticks 1-768; "
                        "default 16 steps)")
    p.add_argument("--swing", type=float, help="for set: 0 = straight, up to 1 = off-beats a half step late")
    p.add_argument("--notes", metavar="JSON",
                   help='for set: a JSON array - [[start,pitch,velocity,length], ...] or '
                        '[{"start":0,"pitch":36,"velocity":1.0,"length":4}, ...]')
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

    p = sub.add_parser("raw", parents=[common], help="send a raw request object, e.g. raw '{\"cmd\":\"ping\"}'")
    p.add_argument("request")

    return ap


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)

    # common options may have been given before or after the subcommand
    args.port = getattr(args, "port", None)
    args.pid = getattr(args, "pid", None)
    args.index = getattr(args, "index", 0)
    args.human = getattr(args, "human", False)
    args.timeout = getattr(args, "timeout", 20.0)

    if args.command == "instances":
        live = osx.discover(clean_stale=args.clean)
        stale = [] if args.clean else osx.stale_cards()
        if args.human:
            if not live:
                print("no running ErraSynth instance (looked in %s)" % osx.instance_dir())
            for i in live:
                print("  pid %-7s port %-6s preset %s" % (i.pid, i.port, i.info.get("preset", "?")))
            if stale:
                print("  (%d leftover card(s) from killed instances - rerun with --clean to remove)"
                      % len(stale))
            return 0
        payload = [{"pid": i.pid, "port": i.port, **i.info} for i in live]
        if stale:
            payload = {"instances": payload, "staleCards": len(stale)}
        emit(payload, False)
        return 0

    try:
        client = osx.connect(port=args.port, pid=args.pid, index=args.index)
    except osx.NotFound as e:
        print(json.dumps({"ok": False, "error": str(e)}))
        return 2

    try:
        if args.command == "info":
            r = client.hello()
            emit(r, args.human, "ErraSynth %s   pid %s   port %s   preset %s   %s controls"
                 % (r.get("version"), r.get("pid"), r.get("port"), r.get("preset"), r.get("controls")))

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
            if len(args.names) == 1:
                r = client.raw({"cmd": "get", "name": args.names[0]})
                if not r.get("ok"):
                    emit(r, True, "error: " + r.get("error", "?"))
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
                emit(r, True, "error: " + r.get("error", "?"))
                return 3
            emit(r, args.human, "%s = %s" % (r["name"], _fmt(r["value"])))

        elif args.command == "setmany":
            values = {}
            for pair in args.pairs:
                if "=" not in pair:
                    print(json.dumps({"ok": False, "error": "expected NAME=VALUE, got %r" % pair}))
                    return 2
                name, _, raw = pair.partition("=")
                try:
                    values[name] = float(raw)
                except ValueError:
                    values[name] = raw
            r = client.raw({"cmd": "setMany", "values": values})
            emit(r, args.human, ", ".join("%s = %s" % (k, _fmt(v)) for k, v in r.get("applied", {}).items()))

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
            if args.duration > 0:
                time.sleep(args.duration)
                client.note_off(args.number, args.channel)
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

        elif args.command == "raw":
            request = json.loads(args.request)
            r = client.raw(request)
            emit(r, args.human, json.dumps(r, indent=2, ensure_ascii=False))
            if not r.get("ok"):
                return 3

    except osx.ErraSynthError as e:
        print(json.dumps({"ok": False, "error": str(e)}))
        return 3
    except (ConnectionError, OSError) as e:
        print(json.dumps({"ok": False, "error": "lost the connection to port %s: %s" % (client.port, e)}))
        return 4

    return 0


if __name__ == "__main__":
    sys.exit(main())
