#!/usr/bin/env python3
"""MCP server for ErraSynth - lets an AI agent drive the synth with real tools.

Speaks the Model Context Protocol over stdio, so any MCP-capable client (Claude
Desktop / Claude Code / Cursor / ...) can call the tools below directly instead of
shelling out and parsing JSON.

Deliberately dependency-free: the MCP stdio transport is line-delimited JSON-RPC
2.0, so implementing it here means this works on any Python 3.8+ without pip.

Tools
-----
  get_status                 which instance we are talking to
  list_parameters            the whole control surface: names, ranges, units,
                             enum labels and current values
  get_parameter              read one
  set_parameter              write one (clamped; enum labels accepted by name)
  set_parameters             write many at once
  reset_parameters           back to defaults
  list_modulation_sources    what can drive a modulation
  list_modulation_destinations what can be modulated
  list_modulation_connections what is currently wired
  connect_modulation         wire source -> destination with an amount
  set_modulation             change amount / bipolar / stereo / bypass
  disconnect_modulation      unwire
  import_preset              load a .fxp / .SerumPreset / .vital
  save_preset                write the live patch to disk (so the work survives)
  get_preset_name            current preset
  analyze_preset             offline-render it and read back level / spectrum / stereo
  generate_sound             SLOW: render a clip via the AI service into the sampler
  editor_settings            read (or set) the editor preferences
  play_note                  audition: hold a note for N seconds
  all_notes_off              panic
  undo                       step the editor's undo stack (undo/redo/info)
  readout                    diagnose why a driven control reads differently
  page                       bring a tab to the front, optionally snapshot it
  watch                      capture control changes over a bounded window
  collect_diagnostics        plan (writes nothing) or write the plugin's own
                             diagnostics bundle: the build commit, the host, and
                             the recent traces

Client configuration (Claude Desktop style):

    {
      "mcpServers": {
        "errasynth": {
          "command": "python",
          "args": ["C:/.../errasynth/tools/errasynth_mcp.py"]
        }
      }
    }

If several instances run, pin one with ERRA_SYNTH_PORT or ERRA_SYNTH_PID in the
env block of that config.
"""

from __future__ import annotations

import json
import os
import sys
import time
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import errasynth_client as osx  # noqa: E402

SERVER_NAME = "errasynth"
SERVER_VERSION = "1.0.0"

# Most recent first; we echo back whatever the client asks for when we know it.
SUPPORTED_PROTOCOL_VERSIONS = ["2025-06-18", "2025-03-26", "2024-11-05"]
DEFAULT_PROTOCOL_VERSION = "2024-11-05"


def log(*parts):
    """Anything that is not protocol traffic must go to stderr."""
    print("[errasynth-mcp]", *parts, file=sys.stderr, flush=True)


# ---------------------------------------------------------------- connection
#
# One instance per process, revalidated on use. Resolving the instance used to
# mean re-running discovery on every single tool call, and discovery probes
# every port the card folder has ever seen: a folder that has accumulated a few
# hundred stale cards turned that into a ~17 s stall per call. The instance we
# talk to does not move underneath us, so it is kept and pinged before reuse -
# `hello` costs ~20 ms and it still catches the case where the instance was
# closed and its port has since been taken by another.
_cached_client: osx.Client | None = None

# Reading a card folder that has grown past this costs more than everything that
# follows it, so it gets pruned once on the way in. The folder gains a card per
# launch and nothing removes them on exit.
AUTO_PRUNE_CARDS = 200


def reset_client():
    """Forget the cached instance (tests, or after an explicit reconnect)."""
    global _cached_client
    _cached_client = None


def get_client() -> osx.Client:
    global _cached_client

    port = os.environ.get("ERRA_SYNTH_PORT")
    pid = os.environ.get("ERRA_SYNTH_PID")
    try:
        # An explicit hint is cheap to honour - a port is used as given and a pid
        # reads one named card - so those paths never need the cache.
        if port:
            return osx.Client(int(port))
        if pid:
            return osx.connect(pid=int(pid))

        if _cached_client is not None:
            try:
                _cached_client.hello()
                return _cached_client
            except Exception:
                _cached_client = None

        if osx.card_count() > AUTO_PRUNE_CARDS:
            try:
                pruned = osx.prune_cards()
                if pruned["removed"]:
                    log("pruned %d stale instance cards, kept %d"
                        % (pruned["removed"], pruned["kept"]))
            except Exception as e:  # housekeeping must never break a tool call
                log("prune failed:", e)

        _cached_client = osx.connect()
        return _cached_client
    except osx.NotFound as e:
        raise osx.ErraSynthError(str(e))


def _as_text(value) -> str:
    return json.dumps(value, ensure_ascii=False, indent=1, sort_keys=False)


# ---------------------------------------------------------------- tools
def tool_get_status(_args: dict) -> str:
    client = get_client()
    info = client.hello()
    info["instanceDir"] = osx.instance_dir()
    live = osx.discover()
    info["otherInstances"] = [{"pid": i.pid, "port": i.port} for i in live if i.port != client.port]
    return _as_text(info)


def tool_list_parameters(args: dict) -> str:
    client = get_client()
    prefix = args.get("prefix") or None
    params = client.schema(prefix)
    if args.get("names_only"):
        return _as_text([p["name"] for p in params])
    # Default to the compact form: an agent rarely needs all 785 values up front,
    # and dumping them all wastes the context window.
    if args.get("values", True) is False:
        for p in params:
            p.pop("value", None)
    return _as_text({"count": len(params), "parameters": params})


def tool_get_parameter(args: dict) -> str:
    client = get_client()
    names = args.get("names")
    if names:
        return _as_text(client.get_many(names))
    return _as_text(client.call(cmd="get", name=_require(args, "name")))


def tool_set_parameter(args: dict) -> str:
    client = get_client()
    name = _require(args, "name")
    if "label" in args:
        return _as_text({"name": name, "value": client.set_label(name, args["label"])})
    value = _require(args, "value")
    try:
        value = float(value)
    except (TypeError, ValueError):
        pass                       # a label; the synth resolves it
    return _as_text({"name": name, "value": client.set(name, value)})


def tool_set_parameters(args: dict) -> str:
    client = get_client()
    values = _require(args, "values")
    if not isinstance(values, dict):
        raise osx.ErraSynthError("'values' must be an object of name -> value")
    return _as_text(client.set_many(values))


def tool_reset_parameters(args: dict) -> str:
    client = get_client()
    return _as_text({"reset": client.reset(args.get("name"), args.get("prefix"))})


def tool_list_modulation_sources(_args: dict) -> str:
    return _as_text(get_client().mod_sources())


def tool_list_modulation_destinations(_args: dict) -> str:
    return _as_text(get_client().mod_destinations())


def tool_list_modulation_connections(_args: dict) -> str:
    return _as_text(get_client().mod_list())


def tool_connect_modulation(args: dict) -> str:
    client = get_client()
    return _as_text(client.mod_connect(
        _require(args, "source"), _require(args, "destination"),
        args.get("amount"), args.get("bipolar"), args.get("stereo")))


def tool_set_modulation(args: dict) -> str:
    client = get_client()
    fields = {k: args[k] for k in ("amount", "power", "bipolar", "stereo", "bypass") if k in args}
    if not fields:
        raise osx.ErraSynthError("give at least one of amount / power / bipolar / stereo / bypass")
    return _as_text(client.mod_set(_require(args, "source"), _require(args, "destination"), **fields))


def tool_disconnect_modulation(args: dict) -> str:
    return _as_text(get_client().mod_disconnect(_require(args, "source"), _require(args, "destination")))


def tool_import_preset(args: dict) -> str:
    client = get_client()
    path = _require(args, "path")
    if not os.path.isfile(path):
        raise osx.ErraSynthError("no such file: %s" % path)
    reply = client.import_preset(path)
    if not reply.get("ok"):
        raise osx.ErraSynthError(reply.get("message") or reply.get("error") or "import failed")
    return _as_text(reply)


def tool_get_preset_name(_args: dict) -> str:
    return _as_text({"preset": get_client().preset()})


def tool_analyze_preset(args: dict) -> str:
    # The only tool here that looks at the audio rather than the parameters, so
    # it is what turns "I set the knob" into "the sound actually moved".
    client = get_client()
    path = args.get("path")
    if path and not os.path.isfile(path):
        raise osx.ErraSynthError("no such file: %s" % path)

    reading = client.analyze(
        path=path,
        seconds=float(args.get("seconds", 2.0)),
        note=int(args.get("note", 60)),
        velocity=float(args.get("velocity", 0.8)),
    )
    # A failed import reports itself in the same payload, so check before
    # handing back numbers that describe whatever was loaded all along.
    if not reading.get("ok"):
        raise osx.ErraSynthError(reading.get("error") or reading.get("message") or "analysis failed")
    return _as_text(reading)


def tool_editor_settings(args: dict) -> str:
    # Only send what was actually given: the command rewrites only the keys it
    # receives and answers with the whole document, so omitting a key is how you
    # read without changing anything.
    values = {k: v for k, v in args.items() if v is not None}
    return _as_text(get_client().settings(**values))


def tool_list_skin_colours(args: dict) -> str:
    # No arguments on purpose. A caller that has to name a prefix before it can
    # find out what the names are is a caller that will guess one.
    return _as_text(get_client().skin("list"))


def tool_set_skin_colours(args: dict) -> str:
    values = _require(args, "values")
    if not isinstance(values, dict) or not values:
        raise ValueError("values must be a non-empty object of slot name -> colour")

    client = get_client()
    result = client.skin("setMany", values=values)

    # Saving is the second verb rather than a second tool: "apply these and keep
    # them" is one intention, and splitting it would let a model do the first
    # half and forget the second.
    if args.get("save"):
        result = dict(result)
        result["saved"] = client.skin("save", name=args["save"],
                                      description=args.get("description", ""))
    return _as_text(result)


def tool_set_skin_style(args: dict) -> str:
    values = _require(args, "values")
    if not isinstance(values, dict) or not values:
        raise ValueError("values must be a non-empty object of style key -> value")
    return _as_text(get_client().skin("setStyle", values=values))


def tool_load_skin(args: dict) -> str:
    return _as_text(get_client().skin("load", name=_require(args, "name")))


def tool_play_note(args: dict) -> str:
    client = get_client()
    note = int(_require(args, "note"))
    velocity = float(args.get("velocity", 0.8))
    duration = float(args.get("duration", 1.0))
    channel = int(args.get("channel", 1))

    client.note_on(note, velocity, channel)
    if duration > 0:
        time.sleep(duration)
        client.note_off(note, channel)
    return _as_text({"note": note, "velocity": velocity, "heldSeconds": duration})


def tool_all_notes_off(_args: dict) -> str:
    return _as_text(get_client().all_notes_off())


def tool_pattern(args: dict) -> str:
    """The piano roll's note pattern, one tool with an action.

    One tool rather than five because the pattern is one object and the actions
    are read / replace / clear / round-trip / export - a model that has found the
    pattern should not also have to find four more names for it.
    """
    client = get_client()
    action = str(args.get("action") or "get").lower()

    if action == "get":
        return _as_text(client.pattern_get())

    if action == "clear":
        return _as_text(client.pattern_clear())

    if action == "load":
        return _as_text(client.pattern_load(_require(args, "data")))

    if action == "export":
        # The only route onto a host's own timeline: no plugin format can write
        # into a host's piano roll, so the .mid is something the user drags in.
        return _as_text(client.pattern_export())

    if action == "set":
        raw = args.get("notes")
        notes = None
        units = str(args.get("units") or "steps").lower()
        if raw is not None:
            notes = []
            for n in raw:
                if isinstance(n, dict):
                    # Forgiving on key names on purpose: a model writes `vel` or
                    # `len` as readily as `velocity` or `length`, and refusing
                    # them would be a rule about spelling rather than about music.
                    # The position names carry their own unit, so `step`/`steps`
                    # stay steps whatever `units` says.
                    note = {"pitch": int(n.get("pitch", n.get("note", 60))),
                            "velocity": float(n.get("velocity", n.get("vel", 0.8)))}
                    if "start" in n:
                        note["start"] = int(n["start"])
                    else:
                        note["step"] = int(n.get("step", 0))
                    if "length" in n or "len" in n:
                        note["length"] = int(n.get("length", n.get("len", 1)))
                    else:
                        note["steps"] = int(n.get("steps", 1))
                    notes.append(note)
                elif isinstance(n, (list, tuple)):
                    notes.append(list(n))
                else:
                    raise osx.ErraSynthError("a note must be an object or an array")
        return _as_text(client.pattern_set(notes=notes,
                                           length=args.get("length"),
                                           swing=args.get("swing"),
                                           units=units))

    raise osx.ErraSynthError("unknown pattern action '%s' (get|set|clear|load|export)" % action)


def tool_collect_diagnostics(args: dict) -> str:
    # The SETTINGS page's SAVE BUNDLE, for an agent that has no hand to click it.
    # dry_run defaults to True and is the call to make first: it answers "what is
    # in there, and does it contain anything of the user's?" while writing
    # nothing at all - not even the log rotation, which comes back as a number.
    client = get_client()

    # The tool's arguments are snake_case like every other tool here; the port
    # speaks camelCase because it is also spoken by C++. The mapping is in one
    # place so a renamed option cannot work in one direction only.
    pairs = {
        "logs_per_family": "logsPerFamily",
        "include_import_trace": "includeImportTrace",
        "include_settings": "includeSettings",
        "redact_secrets": "redactSecrets",
        "include_instance_cards": "includeInstanceCards",
        "import_trace_tail_kb": "importTraceTailKb",
    }
    options = {port: args[tool] for tool, port in pairs.items() if args.get(tool) is not None}

    if args.get("open_folder"):
        return _as_text(client.diagnostics(action="open"))

    if args.get("dry_run", True):
        reply = client.diagnostics(action="plan", options=options or None)
        reply["dryRun"] = True
        reply["hint"] = ("nothing was written; call again with dry_run=false and "
                         "save_to=<folder or file> to write the zip")
        return _as_text(reply)

    save_to = args.get("save_to")
    if not save_to:
        home = os.path.expanduser("~")
        desktop = os.path.join(home, "Desktop")
        save_to = desktop if os.path.isdir(desktop) else home

    reply = client.diagnostics(action="collect", save_to=save_to, options=options or None)
    if not reply.get("ok"):
        raise osx.ErraSynthError(reply.get("error") or reply.get("message")
                                 or "collecting diagnostics failed")
    return _as_text(reply)


def tool_save_preset(args: dict) -> str:
    """Persist the live patch so the agent's work survives the session."""
    path = _require(args, "path")
    reply = get_client().save_preset(
        path,
        overwrite=bool(args.get("overwrite", False)),
        note=args.get("note"), style=args.get("style"), author=args.get("author"))
    if not reply.get("ok"):
        raise osx.ErraSynthError(reply.get("error") or reply.get("message") or "save failed")
    return _as_text(reply)


def tool_generate_sound(args: dict) -> str:
    """Slow: renders audio through the external service and suspends audio."""
    prompt = _require(args, "prompt")
    reply = get_client().generate(
        prompt,
        seconds=args.get("seconds"), name=args.get("name"), path=args.get("path"),
        endpoint=args.get("endpoint"), model=args.get("model"), key=args.get("key"),
        protocol=args.get("protocol"))
    # generate is sent with raw(), so a service-level refusal arrives as a
    # normal reply with ok:false rather than an exception - surface it as one.
    if not reply.get("ok"):
        raise osx.ErraSynthError(
            "generation failed: %s (httpStatus=%s)"
            % (reply.get("error") or reply.get("message") or "unknown",
               reply.get("httpStatus")))
    return _as_text(reply)


def tool_undo(args: dict) -> str:
    return _as_text(get_client().undo(args.get("action") or "undo"))


def tool_readout(args: dict) -> str:
    return _as_text(get_client().readout(_require(args, "name")))


def tool_page(args: dict) -> str:
    return _as_text(get_client().page(_require(args, "name"),
                                      args.get("snapshot"), args.get("file")))


def tool_watch(args: dict) -> str:
    """Collect N changed events over a bounded window (push mode reduced to a call)."""
    client = get_client()
    seconds = min(max(float(args.get("seconds", 2.0)), 0.1), 30.0)
    hz = min(max(float(args.get("hz", 30.0)), 1.0), 100.0)
    prefix = args.get("prefix") or None
    events = []
    for event in client.watch(seconds=seconds, hz=hz, prefix=prefix):
        events.append(event)
        if len(events) >= 500:            # never flood the model's context
            break
    return _as_text({"captured": len(events), "events": events})


def _require(args: dict, key: str):
    if key not in args or args[key] is None:
        raise osx.ErraSynthError("missing required argument '%s'" % key)
    return args[key]


PARAM_NAME = {
    "type": "string",
    "description": "Control name, e.g. 'filter_1_cutoff'. The human label works too "
                   "('Filter 1 Cutoff'). Enum controls also accept their labels.",
}

TOOLS = [
    {
        "name": "get_status",
        "description": "Which ErraSynth instance this session drives: pid, port, version, "
                       "current preset, number of controls, and any other live instances.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
        "handler": tool_get_status,
    },
    {
        "name": "list_parameters",
        "description": "The control surface. Every parameter comes with min/max, units and - for "
                       "enum controls - the list of allowed labels, so you can pick meaningful "
                       "values instead of guessing numbers. Use 'prefix' to narrow (e.g. 'filter_1', "
                       "'osc_2', 'env_3', 'lfo_1', 'reverb', 'delay').",
        "inputSchema": {
            "type": "object",
            "properties": {
                "prefix": {"type": "string", "description": "only names starting with this"},
                "names_only": {"type": "boolean", "description": "just the names, no metadata"},
                "values": {"type": "boolean", "description": "include current values (default true)"},
            },
            "additionalProperties": False,
        },
        "handler": tool_list_parameters,
    },
    {
        "name": "get_parameter",
        "description": "Read one parameter's full description, or several values at once by passing "
                       "'names'.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": PARAM_NAME,
                "names": {"type": "array", "items": {"type": "string"},
                          "description": "read several at once"},
            },
            "additionalProperties": False,
        },
        "handler": tool_get_parameter,
    },
    {
        "name": "set_parameter",
        "description": "Write one parameter. The value is clamped to the parameter's range and the "
                       "change is reported back. For enum controls send the label (e.g. "
                       "set_parameter('filter_1_model', 'Ladder')) or the index.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": PARAM_NAME,
                "value": {"description": "number, or a label string for enum controls"},
            },
            "required": ["name", "value"],
            "additionalProperties": False,
        },
        "handler": tool_set_parameter,
    },
    {
        "name": "set_parameters",
        "description": "Write several parameters in one call - much better than a burst of "
                       "set_parameter calls when shaping a sound.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "values": {"type": "object", "description": "object of control name -> value"},
            },
            "required": ["values"],
            "additionalProperties": False,
        },
        "handler": tool_set_parameters,
    },
    {
        "name": "reset_parameters",
        "description": "Restore factory defaults - everything, or one parameter ('name'), or a "
                       "whole section ('prefix', e.g. 'reverb').",
        "inputSchema": {
            "type": "object",
            "properties": {"name": {"type": "string"}, "prefix": {"type": "string"}},
            "additionalProperties": False,
        },
        "handler": tool_reset_parameters,
    },
    {
        "name": "list_modulation_sources",
        "description": "Everything that can drive a modulation slot: envelopes, LFOs, random "
                       "sources, macros, MIDI.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
        "handler": tool_list_modulation_sources,
    },
    {
        "name": "list_modulation_destinations",
        "description": "Everything that can be modulated, split into mono and poly destinations.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
        "handler": tool_list_modulation_destinations,
    },
    {
        "name": "list_modulation_connections",
        "description": "The modulation matrix as it stands: source, destination, amount, and the "
                       "bipolar / stereo / bypass flags.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
        "handler": tool_list_modulation_connections,
    },
    {
        "name": "connect_modulation",
        "description": "Wire a source to a destination. This is how you make the patch move - a "
                       "static parameter value is usually the boring answer.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "source": {"type": "string", "description": "e.g. 'lfo_1', 'env_2', 'macro_control_1'"},
                "destination": {"type": "string", "description": "e.g. 'filter_1_cutoff'"},
                "amount": {"type": "number", "description": "-1..1, how deep"},
                "bipolar": {"type": "boolean"},
                "stereo": {"type": "boolean"},
            },
            "required": ["source", "destination"],
            "additionalProperties": False,
        },
        "handler": tool_connect_modulation,
    },
    {
        "name": "set_modulation",
        "description": "Change an existing connection's depth or flags. Amount 0 makes it inert "
                       "without losing the routing.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "source": {"type": "string"},
                "destination": {"type": "string"},
                "amount": {"type": "number"},
                "power": {"type": "number"},
                "bipolar": {"type": "boolean"},
                "stereo": {"type": "boolean"},
                "bypass": {"type": "boolean"},
            },
            "required": ["source", "destination"],
            "additionalProperties": False,
        },
        "handler": tool_set_modulation,
    },
    {
        "name": "disconnect_modulation",
        "description": "Remove a modulation routing.",
        "inputSchema": {
            "type": "object",
            "properties": {"source": {"type": "string"}, "destination": {"type": "string"}},
            "required": ["source", "destination"],
            "additionalProperties": False,
        },
        "handler": tool_disconnect_modulation,
    },
    {
        "name": "import_preset",
        "description": "Load a preset file: Serum 1 (.fxp), Serum 2 (.SerumPreset) or Vital "
                       "(.vital). Good starting point before tweaking - then adjust with "
                       "set_parameter / connect_modulation.",
        "inputSchema": {
            "type": "object",
            "properties": {"path": {"type": "string", "description": "absolute path to the preset"}},
            "required": ["path"],
            "additionalProperties": False,
        },
        "handler": tool_import_preset,
    },
    {
        "name": "get_preset_name",
        "description": "Name of the currently loaded preset.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
        "handler": tool_get_preset_name,
    },
    {
        "name": "analyze_preset",
        "description": "Render the patch offline and read back what it actually sounds like: "
                       "rmsDb / peakDb / crest, zcr, attackMs, centroidHz / bandwidthHz, bandsDb "
                       "(8 log bands from 40 Hz up), and midRms / sideToMidDb / correlation for "
                       "stereo, plus 'fingerprint', a coarse id over all of them. It is the only "
                       "tool that sees the audio, so use it to confirm a change landed rather "
                       "than assuming it did - and to tell two failures apart: right level but "
                       "wrong shape usually means the wavetable did not load, right shape but "
                       "wrong level usually means the master trim is off. It reports direction, "
                       "not taste: higher centroidHz is brighter, longer attackMs is slower, "
                       "higher sideToMidDb is wider, and whether the result is any good is the "
                       "user's call - report the numbers, not a verdict. Read it more than once. "
                       "The first render after a parameter change is a step transient (half the "
                       "zero-crossing rate, energy spread over more bands) and looks like a "
                       "wrong answer rather than a stale one; later renders of one unchanged "
                       "patch land on a set of discrete states rather than a single value - six "
                       "of them spanned 6 dB of level and 42 Hz of centroid. So discard the "
                       "first, compare medians, and only believe a change whose reading falls "
                       "outside the set of readings the unchanged patch produced. The centroid "
                       "axis is the sharper one; rmsDb scatters in dB and needs a bigger move. "
                       "Level figures average the channels, so they are blind to stereo - "
                       "mid/side is the pair that moves for width or spread. 'fingerprint' can "
                       "differ between identical renders, so it is a hint that something moved, "
                       "not proof.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "path": {"type": "string",
                         "description": "import this preset first; omit to measure whatever is "
                                        "already loaded"},
                "seconds": {"type": "number", "description": "render length 0.05-30, default 2"},
                "note": {"type": "integer", "description": "MIDI note to render, default 60"},
                "velocity": {"type": "number", "description": "0-1, default 0.8"},
            },
            "additionalProperties": False,
        },
        "handler": tool_analyze_preset,
    },
    {
        "name": "editor_settings",
        "description": "Read the editor preferences, and optionally change one. They live in "
                       "settings.json beside the plugin's other state and are shared with the "
                       "editor, so a script and a user flip the same switch. flagImportGaps "
                       "decides whether the import report flags itself in the toolbar when an "
                       "imported preset could not be mapped faithfully - the report stays "
                       "available either way, only the flagging changes.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "flagImportGaps": {"type": "boolean",
                                   "description": "omit to only read the current value"},
            },
            "additionalProperties": False,
        },
        "handler": tool_editor_settings,
    },
    {
        "name": "list_skin_colours",
        "description": "List the editor's 59 colour slots: the short name of each, its group "
                       "(palette / editor / accents), and the colour it holds now - plus the "
                       "skins this build can wear, the folder they live in, the window's "
                       "shape block, and any section overrides the skin pins (a slot that a "
                       "region keeps for itself says so in `overriddenIn`). Read this "
                       "before setting a colour: those names are the whole vocabulary, and "
                       "one you invent comes back refused by name. pageBg is the page behind "
                       "everything, bodyText is what labels are drawn in, widgetBg is the "
                       "surface controls sit on; the accent pairs (osc/osc2, reverb/reverb2) "
                       "are the module colour and the far stop of its gradient.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
        "handler": tool_list_skin_colours,
    },
    {
        "name": "set_skin_colours",
        "description": "Set one or more colour slots and apply them live. Colours are "
                       "'#aarrggbb', '#rrggbb' or [r, g, b] with 0..255 channels. The change "
                       "is NOT written to disk unless you pass `save` - the plugin's undo "
                       "button takes a live change back, so this is the safe way to show a "
                       "user a direction before they commit to it.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "values": {"type": "object",
                           "description": "slot name -> colour, e.g. {\"pageBg\": \"#ff101014\"}"},
                "save": {"type": "string",
                         "description": "also write the result as a skin with this name; it "
                                        "becomes the skin the next launch opens with"},
                "description": {"type": "string",
                                "description": "one line stored beside the saved skin"},
            },
            "required": ["values"],
            "additionalProperties": False,
        },
        "handler": tool_set_skin_colours,
    },
    {
        "name": "set_skin_style",
        "description": "Set the skin's SHAPE - the half no colour list shows. Keys: shape "
                       "('neu' shades surfaces from a light at the top left, 'flat' draws "
                       "plain borders), radius, shadow (how far the shading spreads), depth "
                       "(how dark it is, 0-6), lightBias (0 = light straight above, 1 = 45 "
                       "degrees from the top left), light and dark (the highlight and shadow "
                       "colour of every raised surface). list_skin_colours returns the current "
                       "values and each key's range. A dark skin needs this: with the stock "
                       "light of #ffffff a dark page keeps a white highlight on every edge, "
                       "which reads as a rendering fault - pass shape 'flat' and a dark light "
                       "in the same call. Live and not written to disk; undo takes it back.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "values": {"type": "object",
                           "description": "style key -> value, e.g. "
                                          "{\"shape\": \"flat\", \"depth\": 1.5}"},
            },
            "required": ["values"],
            "additionalProperties": False,
        },
        "handler": tool_set_skin_style,
    },
    {
        "name": "load_skin",
        "description": "Wear an existing skin by name (the names come from list_skin_colours). "
                       "This is the SKIN menu's pick, so it also becomes the skin the next "
                       "launch opens with.",
        "inputSchema": {
            "type": "object",
            "properties": {"name": {"type": "string", "description": "a name from list_skin_colours"}},
            "required": ["name"],
            "additionalProperties": False,
        },
        "handler": tool_load_skin,
    },
    {
        "name": "play_note",
        "description": "Hold a note for a moment so the sound can be heard or captured. Use it to "
                       "audition what you just changed.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "note": {"type": "integer", "description": "MIDI note 0-127, 60 = middle C"},
                "velocity": {"type": "number"},
                "duration": {"type": "number", "description": "seconds to hold; 0 leaves it on"},
                "channel": {"type": "integer"},
            },
            "required": ["note"],
            "additionalProperties": False,
        },
        "handler": tool_play_note,
    },
    {
        "name": "all_notes_off",
        "description": "Stop everything that is sounding.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
        "handler": tool_all_notes_off,
    },
    {
        "name": "pattern",
        "description": "The piano roll's note pattern - the internal sequencer plays it in time "
                       "with the host's transport, on the ROLL tab. action=get reads it (with the "
                       "serialised `data` string the host's project file stores), action=set "
                       "replaces the whole pattern, action=clear empties it, action=load puts back "
                       "a string action=get returned, and action=export writes one pass as a .mid "
                       "under Documents\\ErraSynth\\MIDI for the user to drag into their DAW "
                       "(moving the pattern into the host's own timeline is a drag, not a plugin "
                       "feature - no format lets us write it there). Positions and lengths are in "
                       "TICKS by default - 96 to the quarter note, so 24 to a sixteenth-note step; "
                       "the reply says `ppq` and `units`. Set units=\"ticks\" only for sub-step "
                       "placement; every other client should stay on steps. A note is "
                       "{start, pitch, velocity, length} or [start, pitch, velocity, length].",
        "inputSchema": {
            "type": "object",
            "properties": {
                "action": {"type": "string",
                           "enum": ["get", "set", "clear", "load", "export"],
                           "description": "default get"},
                "units": {"type": "string",
                          "enum": ["steps", "ticks"],
                          "description": "for action=set: what `start`/`length` and the array form "
                                         "mean. \"steps\" (default) = sixteenth notes; \"ticks\" = "
                                         "96 to the quarter note, what action=get returns"},
                "notes": {"type": "array",
                          "description": "for action=set: the whole pattern. Each note is "
                                         "{start, pitch, velocity, length} or [start, pitch, "
                                         "velocity, length], in `units`. Notes past the pattern "
                                         "length are dropped and out-of-range values are clamped.",
                          "items": {"type": ["object", "array"]}},
                "length": {"type": "integer",
                           "description": "for action=set: pattern length in `units` "
                                          "(steps 1-32, or ticks 1-768; default one bar)"},
                "swing": {"type": "number",
                          "description": "for action=set: 0 = straight, up to 1 = the off-beats a half step late"},
                "data": {"type": "string",
                         "description": "for action=load: the serialised pattern action=get returned"},
            },
            "additionalProperties": False,
        },
        "handler": tool_pattern,
    },
    {
        "name": "collect_diagnostics",
        "description": "Plan or write a diagnostics bundle - what the SETTINGS page's SAVE BUNDLE "
                       "does, for a caller with no hand to click it. dry_run defaults to true and "
                       "writes NOTHING (it does not even rotate the log folder); it returns every "
                       "entry a bundle would carry, which is how to find out whether a report can "
                       "be assembled without shipping the user's machine. Set dry_run=false with "
                       "save_to to write the zip - the entries are then exactly the ones the plan "
                       "listed, from the same collector inside the plugin. Among the options, "
                       "redact_secrets is the one to be careful with: false ships settings.json "
                       "with API keys in the clear.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "dry_run": {"type": "boolean",
                            "description": "true (default) = list what would go in and write nothing; false = write the zip"},
                "save_to": {"type": "string",
                            "description": "a folder or a .zip path, for dry_run=false; defaults to the desktop"},
                "open_folder": {"type": "boolean",
                                "description": "reveal the log folder instead of collecting anything"},
                "logs_per_family": {"type": "integer",
                                    "description": "how many of each trace family to take (default 10; 0 = none)"},
                "redact_secrets": {"type": "boolean",
                                   "description": "default true; false ships settings.json with its API keys in the clear"},
                "include_settings": {"type": "boolean",
                                     "description": "include settings.json at all (default true)"},
                "include_import_trace": {"type": "boolean",
                                         "description": "include the preset/wavetable import breadcrumb (default true)"},
                "include_instance_cards": {"type": "boolean",
                                           "description": "one small json per running instance (default false)"},
                "import_trace_tail_kb": {"type": "integer",
                                         "description": "how much of import_trace.log to take (default 512 KB)"},
            },
            "additionalProperties": False,
        },
        "handler": tool_collect_diagnostics,
    },
    {
        "name": "save_preset",
        "description": "Write the live patch to disk so the work survives the session. "
                       "The extension picks the format (.vital / .errasynth / .fxp Serum 1). "
                       "An existing file is refused unless overwrite is true; the refusal "
                       "names the file. This is how a sound you built gets kept - without it "
                       "the agent can shape a preset but cannot leave it behind.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "path": {"type": "string", "description": "destination path; extension picks the format"},
                "overwrite": {"type": "boolean", "description": "default false; allow replacing an existing file"},
                "note": {"type": "string", "description": "author note (.fxp has no room for it)"},
                "style": {"type": "string", "description": "preset style (.errasynth/.vital only)"},
                "author": {"type": "string", "description": "author field"},
            },
            "required": ["path"],
            "additionalProperties": False,
        },
        "handler": tool_save_preset,
    },
    {
        "name": "generate_sound",
        "description": "Ask the configured sound-generation service for a short clip and load "
                       "it into the sample oscillator. SLOW (tens of seconds to minutes) and "
                       "suspends audio while it renders - tell the user before calling. Uses "
                       "the AI page's endpoint/model/key unless overridden. On a service "
                       "refusal the error and httpStatus are reported, not collapsed.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "prompt": {"type": "string", "description": "what to generate"},
                "seconds": {"type": "number", "description": "length; clamped to the configured cap"},
                "name": {"type": "string", "description": "name for the generated take"},
                "path": {"type": "string", "description": "override the output .wav path"},
                "endpoint": {"type": "string", "description": "override the saved endpoint"},
                "model": {"type": "string", "description": "override the saved model"},
                "key": {"type": "string", "description": "override the saved API key"},
                "protocol": {"type": "string", "enum": ["openai", "seed-audio"],
                             "description": "override the request dialect"},
            },
            "required": ["prompt"],
            "additionalProperties": False,
        },
        "handler": tool_generate_sound,
    },
    {
        "name": "undo",
        "description": "Step the editor's own undo stack (the same one Ctrl+Z drives). A param "
                       "drag is one step, a preset switch is one step; LFO shapes, routes and "
                       "the module rack all come back with it. action=info reports canUndo, "
                       "canRedo, depth and position without moving the cursor.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "action": {"type": "string", "enum": ["undo", "redo", "info"],
                           "description": "default undo"},
            },
            "additionalProperties": False,
        },
        "handler": tool_undo,
    },
    {
        "name": "readout",
        "description": "Diagnose why a driven control reads differently from its slider: raw "
                       "value, readout state and the driven value the engine actually uses. "
                       "For chasing 'I set it but the sound did not move'.",
        "inputSchema": {
            "type": "object",
            "properties": {"name": PARAM_NAME},
            "required": ["name"],
            "additionalProperties": False,
        },
        "handler": tool_readout,
    },
    {
        "name": "page",
        "description": "Bring an editor tab to the front by name (AI, OSC, SAMPLE, FX, MODULES, "
                       "MATRIX, ROLL, REC, TRANSCRIBE, PRESETS). snapshot=<path> writes that "
                       "page as a PNG via the component's own renderer (PrintWindow is black "
                       "on this window). file=<path> hands a file to the page - TRANSCRIBE "
                       "takes one. The SETTINGS overlay is not a tab and cannot be opened here.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "description": "the tab label, e.g. SAMPLE"},
                "snapshot": {"type": "string", "description": "optional .png path to render the page to"},
                "file": {"type": "string", "description": "optional file to hand to the page (TRANSCRIBE)"},
            },
            "required": ["name"],
            "additionalProperties": False,
        },
        "handler": tool_page,
    },
    {
        "name": "watch",
        "description": "Capture control changes over a bounded window (push mode reduced to a "
                       "single call): opens a watch subscription, collects changed events for "
                       "`seconds` (default 2, max 30) at `hz` (default 30), and returns them as "
                       "a list, capped at 500 events. Use it to see what actually moved while "
                       "a note plays or a modulation runs.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "seconds": {"type": "number", "description": "capture window, 0.1-30 (default 2)"},
                "hz": {"type": "number", "description": "poll rate, 1-100 (default 30)"},
                "prefix": {"type": "string", "description": "only watch controls with this name prefix"},
            },
            "additionalProperties": False,
        },
        "handler": tool_watch,
    },
]

TOOLS_BY_NAME = {t["name"]: t for t in TOOLS}


def tools_list_payload():
    return [{"name": t["name"], "description": t["description"], "inputSchema": t["inputSchema"]}
            for t in TOOLS]


# ---------------------------------------------------------------- JSON-RPC
def send(message: dict):
    sys.stdout.write(json.dumps(message, ensure_ascii=False) + "\n")
    sys.stdout.flush()


def reply(msg_id, result):
    send({"jsonrpc": "2.0", "id": msg_id, "result": result})


def fail(msg_id, code: int, message: str, data=None):
    error = {"code": code, "message": message}
    if data is not None:
        error["data"] = data
    send({"jsonrpc": "2.0", "id": msg_id, "error": error})


def handle(message: dict):
    method = message.get("method")
    msg_id = message.get("id")
    params = message.get("params") or {}
    is_notification = msg_id is None

    try:
        if method == "initialize":
            asked = params.get("protocolVersion")
            version = asked if asked in SUPPORTED_PROTOCOL_VERSIONS else DEFAULT_PROTOCOL_VERSION
            reply(msg_id, {
                "protocolVersion": version,
                "capabilities": {"tools": {"listChanged": False}},
                "serverInfo": {"name": SERVER_NAME, "version": SERVER_VERSION},
                "instructions": (
                    "Controls a running ErraSynth synthesiser. Start with get_status, then "
                    "list_parameters (narrow it with a prefix) to see what the patch exposes. "
                    "Enum parameters report their allowed labels, so prefer a label over a "
                    "number. To make a sound move, wire a modulation source to a destination "
                    "with connect_modulation rather than just setting a static value, and use "
                    "play_note to audition the result. After changing anything that is supposed "
                    "to alter the tone, call analyze_preset to confirm it actually did - it is "
                    "the only tool that sees the audio. Throw away the first render (it is a "
                    "step transient), then render a few more and compare medians: identical "
                    "renders of one patch do not agree, so a single number proves nothing. It "
                    "reports direction, not taste: leave the verdict on whether the sound is "
                    "good to the user. When something looks wrong with the plugin itself rather "
                    "than with the patch - it froze the host on removal, an import misbehaved, a "
                    "control did not do anything - collect_diagnostics (dry_run first) gathers "
                    "the build commit, the host and the plugin's own traces into one zip; its "
                    "SUMMARY.txt and README-diagnostics.txt explain what each file is."
                ),
            })
            return

        if method in ("notifications/initialized", "initialized"):
            return                                   # notification, no reply

        if method == "ping":
            if not is_notification:
                reply(msg_id, {})
            return

        if method == "tools/list":
            reply(msg_id, {"tools": tools_list_payload()})
            return

        if method == "tools/call":
            name = params.get("name")
            arguments = params.get("arguments") or {}
            tool = TOOLS_BY_NAME.get(name)
            if tool is None:
                fail(msg_id, -32602, "unknown tool: %s" % name)
                return
            try:
                text = tool["handler"](arguments)
                reply(msg_id, {"content": [{"type": "text", "text": text}], "isError": False})
            except osx.ErraSynthError as e:
                # a normal, expected failure (bad name, no instance) - tell the model
                reply(msg_id, {"content": [{"type": "text", "text": str(e)}], "isError": True})
            except Exception as e:                   # noqa: BLE001
                log("tool %s raised:" % name, traceback.format_exc())
                reply(msg_id, {"content": [{"type": "text", "text": "%s: %s" % (type(e).__name__, e)}],
                               "isError": True})
            return

        if method in ("resources/list", "prompts/list"):
            if not is_notification:
                reply(msg_id, {"resources": []} if method.startswith("resources") else {"prompts": []})
            return

        if is_notification:
            return

        fail(msg_id, -32601, "method not found: %s" % method)

    except Exception as e:                            # noqa: BLE001
        log("handler blew up:", traceback.format_exc())
        if not is_notification:
            fail(msg_id, -32603, "internal error: %s" % e)


def main() -> int:
    log("ready; instances in", osx.instance_dir())
    for raw in sys.stdin:
        line = raw.strip()
        if not line:
            continue
        try:
            message = json.loads(line)
        except json.JSONDecodeError as e:
            log("ignoring malformed line:", e)
            continue
        handle(message)
    log("stdin closed, exiting")
    return 0


if __name__ == "__main__":
    sys.exit(main())
