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
  list_instances             running instances and their explicit edit targets
  list_parameters            the whole control surface: names, ranges, units,
                             enum labels and current values
  get_parameter              read one
  set_parameter              write one (clamped; enum labels accepted by name)
  set_parameters             write many at once
  reset_parameters           parameter defaults only
  list_modulation_sources    what can drive a modulation
  list_modulation_destinations what can be modulated
  list_modulation_connections what is currently wired
  connect_modulation         wire source -> destination with an amount
  set_modulation             change amount / bipolar / stereo / bypass
  disconnect_modulation      unwire
  import_preset              load a .errasynth / .fxp / .SerumPreset / .vital
  save_preset                write the live patch to disk (so the work survives)
  get_preset_name            current preset
  analyze_preset             offline-render it and read back level / spectrum / stereo
  export_result              render once and write wav + preset + sidecar (portable)
  wavetable                  search, rank, generate, replace and verify OSC 1-3 tables
  wave_frame                 inspect and edit wavetable keyframes and morph mode
  lfo_shape                  read, preview or set LFO points (separate from routing)
  library                    the four on-disk libraries: browse, load and save tables
  sample                     measure an audio file, or cut it into a playable zone kit
  transcribe                 audio file in, notes onto the piano roll (slow)
  generate_sound             SLOW: render a clip via the AI service into the sampler
  editor_settings            read (or set) the editor preferences
  play_note                  audition: hold a note for N seconds
  all_notes_off              panic
  undo                       step the editor's undo stack (undo/redo/info)
  readout                    diagnose why a driven control reads differently
  page                       bring a tab to the front, optionally snapshot it
  watch                      capture control changes over a bounded window
  listen                     HEARING-CAPABLE MODELS ONLY: record live output to
                             a wav (exposed only when ERRASYNTH_HEARING=1)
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

If several instances run, every tool takes `instance` ('pid:16332' / 'port:9766')
to aim at one; list_instances says which are open. ERRA_SYNTH_PORT or
ERRA_SYNTH_PID in the env block pins the whole server to one and is what a
config that only ever wants that instance should use.
"""

from __future__ import annotations

import base64
import math
import statistics
from collections import Counter
from pathlib import Path
import contextvars
import json
import difflib
import os
import queue
import sys
import threading
import time
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import errasynth_client as osx  # noqa: E402
import agent_draft as draft  # noqa: E402
import agent_feedback as feedback  # noqa: E402

SERVER_NAME = "errasynth"
SERVER_VERSION = "1.15.2"
NATIVE_WINDOWS = sys.platform == "win32" and getattr(sys, "frozen", False)
FIRST_READ_SECONDS = 2.0
PARTIAL_HINT = ("The instance answered, but the patch is incomplete. Wait for the host UI "
                "to respond, then verify this same target with get_status before editing.")
LOCAL_HINT = ("Keep the intended plug-in open. Run AI > External Agent > TEST CONNECTION "
              "and use a fresh COPY PROMPT in the same local user session. Do not guess another port."
              if sys.platform == "win32" else
              "Keep the intended plug-in open. In AI > External Agent, copy a fresh prompt or review "
              "the Python path. Run the Bridge locally as the same user. Do not guess another port.")
PROFILE_HINT = ("Windows reports different roaming folders to this Bridge. Check the local "
                "agent environment and the current plug-in's Bridge path without sharing private paths. ")

# Most recent first; we echo back whatever the client asks for when we know it.
SUPPORTED_PROTOCOL_VERSIONS = ["2025-06-18", "2025-03-26", "2024-11-05"]
DEFAULT_PROTOCOL_VERSION = "2024-11-05"


def log(*parts):
    """Anything that is not protocol traffic must go to stderr."""
    print("[errasynth-mcp]", *parts, file=sys.stderr, flush=True)


# ---------------------------------------------------------------- connection
#
# Which instance a tool talks to is a per-call decision, not a per-process one.
# Two instances at once is the ordinary case - the standalone while a patch is
# being built, the plugin inside a DAW while the result is being checked - and
# an agent that can only ever reach "the newest one" is an agent that silently
# edits the wrong patch, because both answer ok:true. So every tool takes an
# optional `instance`, resolved per call through a contextvar (set once in the
# dispatcher, so a tool cannot forget to honour it) and cached per port.
#
# Sharing one cached client was also why a first call was slow: discovery
# probes every port the card folder has ever seen. Reuse is revalidated with
# `hello` (~20 ms) instead of re-running discovery, and that still catches the
# case where the instance was closed and its port has since been taken.
_session_client = contextvars.ContextVar("errasynth_handoff", default=None)
_instance_spec = contextvars.ContextVar("errasynth_instance", default=None)
_edit_scope = contextvars.ContextVar("errasynth_edit", default=None)
# Listing can refresh read clients but cannot authorize a replacement for writes.
_edit_ids: dict[str, str] = {}
_clients: dict[str, osx.Client] = {}
# Keep target identities across cache misses. A failed hello is not consent
# to switch tracks. Only an explicit list_instances refreshes a binding.
_target_ids: dict[str, str] = {}
#  Tools now run on several workers (see main()), so the cache is touched from
#  more than one thread. The lock covers the dict, not the connection: a Client
#  opens a fresh socket per call, so two workers talking to one instance are
#  safe, and holding the lock across `hello()` would give back the serialisation
#  this change exists to remove.
_clients_lock = threading.Lock()


def reset_client():
    """Forget every cached instance (tests, or after an explicit reconnect)."""
    with _clients_lock:
        _clients.clear()
        _target_ids.clear()
        _edit_ids.clear()


def _remember_client(key, client):
    identity = client.expected_instance_id
    with _clients_lock:
        aliases = (key, "port:%d" % client.port)
        if any(alias in _target_ids and _target_ids[alias] != identity for alias in aliases):
            raise osx.ErraSynthError("instance changed; run list_instances and verify the target again",
                                     "STALE_INSTANCE")
        if identity:
            for alias in aliases:
                _target_ids[alias] = identity
                _edit_ids.setdefault(alias, identity)
            _edit_ids.setdefault("auto", identity)
        if not key.startswith("pid:"):
            _clients[key] = client
    return client


def parse_instance_spec(spec):
    """'pid:123' / 'port:9765' / '123' / 'newest' / None -> (kind, value).

    A bare number is read as a pid when an instance with that pid actually
    exists, and as a port otherwise. A shared pid is ambiguous. Use the
    explicit port returned by list_instances to select one plugin in a DAW.
    """
    if spec is None or spec == "" or spec == "newest" or spec == "default":
        return ("newest", None)

    text = str(spec).strip().lower()
    for prefix in ("pid", "port"):
        if text.startswith(prefix + ":"):
            try:
                value = int(text[len(prefix) + 1:])
            except ValueError:
                raise osx.ErraSynthError(
                    "instance %r: '%s' needs a number after the colon, e.g. '%s:16332'"
                    % (spec, prefix, prefix), "BAD_ARGUMENT")
            return (prefix, value)

    try:
        number = int(text)
    except ValueError:
        raise osx.ErraSynthError(
            "instance %r is not understood - use a pid or port from list_instances, "
            "or 'pid:16332' / 'port:9765'" % (spec,), "BAD_ARGUMENT")

    return ("pid", number) if osx.instance_for_pid(number) is not None else ("port", number)


def live_instances() -> list[dict]:
    """Every answering instance, in discovery order, as plain dicts."""
    out = []
    for i in osx.discover():
        out.append({"pid": i.pid, "port": i.port, "pluginKind": i.info.get("pluginKind"), "preset": i.info.get("preset", ""),
                    "version": i.info.get("version", "")})
    return out


def _no_such_instance(spec, kind, value) -> osx.ErraSynthError:
    live = live_instances()
    if not live:
        return osx.ErraSynthError(
            "no running ErraSynth instance found (looked in %s)" % osx.instance_dir(),
            "NO_INSTANCE")
    known = ", ".join("pid %d (port %d)" % (i["pid"], i["port"]) for i in live)
    return osx.ErraSynthError(
        "instance %r (%s %s) is not running; answering right now: %s"
        % (spec, kind, value, known), "NO_INSTANCE")


def get_client(spec=None) -> osx.Client:
    """The instance this call is aimed at.

    Order of precedence: the `instance` argument, then `ERRA_SYNTH_PORT` /
    `ERRA_SYNTH_PID` (how a whole MCP server is pinned to one instance), then
    the newest instance that answers.
    """
    edit = _edit_scope.get()
    if edit is not None:
        return edit
    if spec is None:
        spec = _instance_spec.get()
    pinned = _session_client.get()
    if pinned is not None:
        if spec != "port:%d" % pinned.port:
            raise osx.ErraSynthError("session target mismatch", "BAD_ARGUMENT")
        return pinned

    kind, value = "newest", None
    try:
        kind, value = parse_instance_spec(spec)

        if kind == "newest":
            env_port = os.environ.get("ERRA_SYNTH_PORT")
            env_pid = os.environ.get("ERRA_SYNTH_PID")
            if env_port:
                kind, value = "port", int(env_port)
            elif env_pid:
                kind, value = "pid", int(env_pid)

        # A host can load another instance between calls. The previously
        # selected plugin still answers hello, but its PID is no longer unique.
        key = "newest" if kind == "newest" else "%s:%d" % (kind, value)
        if kind == "pid":
            return _remember_client(key, osx.connect(pid=value))

        with _clients_lock:
            cached = _clients.get(key)
        if cached is not None:
            try:
                cached.hello()
                return _remember_client(key, cached)
            except Exception:
                with _clients_lock:
                    if _clients.get(key) is cached:
                        _clients.pop(key, None)
                if cached.expected_instance_id:
                    raise

        if kind == "port":
            client = osx.Client(value)
            client.hello()            # a port alone proves nothing about who holds it
        else:
            # Connecting must not sweep other ports or delete registrations.
            # Maintenance is explicit (instances --clean).
            client = osx.connect()

        return _remember_client(key, client)
    except osx.NotFound as e:
        if spec is None or kind == "newest":
            raise osx.ErraSynthError(str(e), "NO_INSTANCE")
        raise _no_such_instance(spec, kind, value)
    except osx.ErraSynthError as e:
        if e.code in ("UNREACHABLE", "TIMEOUT") and kind != "newest":
            raise _no_such_instance(spec, kind, value)
        raise


def _as_text(value) -> str:
    return json.dumps(value, ensure_ascii=False, indent=1, sort_keys=False)


class RichContent(list):
    """A tool result that is not just text.

    MCP carries image blocks natively, and a screenshot handed back as a *path*
    is a screenshot the model cannot see: proving the UI looks right is then
    impossible without giving the agent filesystem access. A handler that
    returns one of these has its list sent through as the content array.
    """


# ---------------------------------------------------------------- tools
GUIDES = {
    "errasynth://guide/start": ("Getting started / 快速接入", "", "## 音色设计决策"),
    "errasynth://guide/design": ("Sound design / 音色设计决策", "## 音色设计决策", "## 先试这条波表路径"),
    "errasynth://guide/wavetable": ("Wavetables and modulation / 波表与调制", "## 先试这条波表路径", "## 用 wave_frame"),
    "errasynth://guide/frames": ("Frame editing / 单帧与 Morph", "## 用 wave_frame", "## 没有听觉能力"),
    "errasynth://guide/feedback": ("Feedback levels / 三级反馈", "## 没有听觉能力", "## 连接方法"),
    "errasynth://guide/full": ("Full guide / 完整指南", "", ""),
}


def guide_text():
    base = Path(sys.executable).parent if getattr(sys, "frozen", False) else Path(__file__).resolve().parents[1]
    path = base / "docs" / "AGENT_QUICKSTART_ZH.md"
    if not path.is_file():
        return {}
    full = path.read_text(encoding="utf-8-sig")
    parts = {}
    for uri, (_, start, end) in GUIDES.items():
        left = full.find(start) if start else 0
        right = full.find(end, left) if end else len(full)
        if 0 <= left < right:
            parts[uri] = full[left:right].strip()
    return parts


def feedback_levels(caps):
    if caps.get("oscillators") is False:
        return {"level1": "Read effectChain, mix controls and routes.",
                "level2": "Compare matched input and output levels on the same host loop.",
                "level3": "Audition or record the same host loop with and without FX. Match loudness for tone comparisons.",
                "liveCapture": False}
    # Pinned CLI sessions exclude listen even when the parent MCP host enables it.
    audio = _session_client.get() is None and hearing_enabled() and bool(caps.get("listen"))
    return {
        "level1": "Read back renderId, keyframes, parameters and modulation routes. For tracked A/B use trackChanges=true on the isolated repeated baseline.",
        "level2": "When isolatedAnalysis is supported use isolated=true for the loaded instrument without its user rack. Use analyze_preset repeats=3 with matched note, velocity and duration. Compare ranges before attributing changes. For slow movement use one 6-30 s render and inspect segments.",
        "level3": ("For tone, compare the same phrase at matched loudness. Give one listening cue. "
                   + ("Use listen only if you can hear the WAV. Let the player choose."
                      if audio else "Ask the player to audition or use REC > OUT. Never claim to hear measurements.")),
        "liveCapture": audio,
        "guide": "errasynth://guide/feedback",
    }


def _signal_path(client):
    """Report configured destinations. A bypassed filter does not imply silence."""
    destinations = {}
    for oscillator in range(1, 4):
        name = f"osc_{oscillator}_destination"
        row = client.call(cmd="get", name=name)
        value = row["value"]
        labels = row.get("labels") or []
        index = int(value - row["min"])
        label = labels[index] if index == value - row["min"] and 0 <= index < len(labels) else None
        destinations[name] = {"value": value, "label": label or None}
    filters = client.get_many([f"filter_{i}_{key}" for i in (1, 2) for key in ("on", "filter_input")])
    return {"destinations": destinations, "filters": filters}


def _frame_checks(oscillators, routes):
    """Explain configured scan limits using existing reads, without sampling modulation."""
    checks = []
    for row in oscillators or ():
        frames = row.get("frames")
        if type(frames) is not int or frames < 1:
            continue
        prefix = f"osc_{row['oscillator']}_"
        name = prefix + "wave_frame"
        controls = row.get("controls") or {}
        base = controls.get(name)
        blend = (controls.get(prefix + "frame_blend") or 0) >= 0.5
        spectral = int(controls.get(prefix + "spectral_morph_type") or 0) != 0
        assigned = [route for route in routes or () if route["destination"] == name]
        issues = []
        if frames == 1 and (assigned or base or blend):
            issues.append("singleFrame")
        elif frames > 1 and base is not None and base > frames - 1:
            issues.append("basePastEnd")
        if blend and spectral:
            issues.append("blendPausedBySpectralMorph")
        if assigned and all(route.get("bypass") is True for route in assigned):
            issues.append("allFrameRoutesBypassed")
        if issues:
            checks.append({"parameter": name, "lastFrame": frames - 1, "issues": issues})
    return checks


def _fx_checks(chain, routes):
    """Flag configured obstacles only. A clear matrix cannot prove audible motion."""
    if not isinstance(chain, dict) or not routes:
        return []
    order = chain.get("order")
    if not isinstance(order, list) or not all(isinstance(e, str) and e for e in order):
        return []
    enabled = chain.get("enabled")
    if not isinstance(enabled, list) or not all(e in order for e in enabled):
        enabled = None
    checks = []
    for route in routes:
        target = route["destination"]
        effect = next((e for e in order if target.startswith(e + "_")), None)
        if not effect:
            continue
        issues = []
        if chain.get("bypassed") is True:
            issues.append("pluginBypassed")
        if enabled is not None and effect not in enabled:
            issues.append("effectOff")
        if route.get("bypass") is True:
            issues.append("routeBypassed")
        if route.get("active") is False:
            issues.append("zeroDepth")
        if issues:
            checks.append({"source": route["source"], "destination": target, "issues": issues})
    return checks


def _read_patch(client, caps, info, design=False):
    # A busy editor or an older plugin must not hide the target identity.
    effect = caps.get("oscillators") is False
    reads = [("routes", client.mod_list)]
    if effect:
        info["oscillators"] = []
    else:
        def pattern_summary():
            pattern = client.pattern_get()
            if caps.get("rollPhrase") and isinstance(pattern.get("performanceSources"), dict):
                info["performanceSources"] = pattern["performanceSources"]
            return pattern.get("count")
        reads.extend([("oscillators", lambda: client.oscillator_status(caps)),
                      ("patternNotes", pattern_summary)])
    if effect or (design and caps.get("effectChain")):
        reads.append(("effectChain", lambda: client.readout("effect_chain_order").get("effectChain")))
    for key, read in reads:
        try:
            value = read()
            if key == "effectChain" and not isinstance(value, dict):
                raise osx.ErraSynthError("Missing effect chain", "PROTOCOL")
            if key == "routes":
                if design:
                    if not isinstance(value, list) or not all(
                            isinstance(r, dict) and all(isinstance(r.get(k), str) and r[k]
                                                        for k in ("source", "destination"))
                            for r in value):
                        raise osx.ErraSynthError("Invalid modulation routes", "PROTOCOL")
                    info["design"]["connections"] = value
                    targets = {}
                    for route in value:
                        targets.setdefault(route["source"], []).append(route["destination"])
                    info["design"]["sharedSources"] = {k: v for k, v in targets.items() if len(v) > 1}
                value = len(value)
            info[key] = value
        except osx.ErraSynthError as error:
            info[key] = None
            if design and key == "routes":
                info["design"].pop("connections", None)
                info["design"].pop("sharedSources", None)
            info.setdefault("unavailable", {})[key] = error.code

    if design:
        info["design"].pop("fxChecks", None)
        checks = _fx_checks(info.get("effectChain"), info["design"].get("connections"))
        if checks:
            info["design"]["fxChecks"] = checks

    if design and not effect:
        info["design"]["frameChecks"] = _frame_checks(
            info.get("oscillators"), info["design"].get("connections"))
        try:
            info["design"]["signalPath"] = _signal_path(client)
        except osx.ErraSynthError as error:
            info.setdefault("unavailable", {})["signalPath"] = error.code


def _preflight(client, caps, info):
    """Sequential observations only. No saved-state baseline is available."""
    result = {
        "factoryInit": "unknown", "unsavedChanges": "unknown", "fullRestore": "unknown", "rack": "unknown",
        "snapshotSupported": caps.get("saveSnapshot"),
        "parameterDefaults": "unknown", "nonDefaultCount": None,
        "sampleZones": None, "sampleEnabled": None,
        "resetScope": "Parameter values only. Does not clear routes, wave sources, LFO curves, sample data, pattern or rack.",
        "beforeReplace": ["save_preset snapshot=true to a fresh .errasynth path"
                          if caps.get("saveSnapshot") else "Back up the instrument manually",
                          "Preserve pattern and rack separately. Verify backups before replacing."],
    }
    missing = []
    evidence = []
    effect = caps.get("oscillators") is False
    if effect:
        result["resetScope"] = "Parameter values only. Preserve routes and LFO curves separately."
        result["beforeReplace"] = ["Back up the host project, FX settings and rack before replacing."]
        if not info.get("effectChain"):
            missing.append("effectChain")
    for key in (("routes",) if effect else ("routes", "patternNotes")):
        count = info.get(key)
        if type(count) is not int or count < 0:
            missing.append(key)
        elif count:
            evidence.append(key)
    tables = info.get("oscillators") or []
    if not effect and (len(tables) != 3 or not all(t.get("renderId") for t in tables)):
        missing.append("waveIdentities")
    try:
        rows = client.schema()
        if not rows or any(not isinstance(r, dict) or not r.get("name") or
                           any(type(r.get(k)) not in (int, float) for k in ("default", "value"))
                           for r in rows):
            raise osx.ErraSynthError("Incomplete parameter schema", "PROTOCOL")
        changed = [r["name"] for r in rows if r["value"] != r["default"]]
        result.update(parameterDefaults="different" if changed else "match",
                      checkedCount=len(rows), nonDefaultCount=len(changed), examples=changed[:6])
        if changed:
            evidence.append("nonDefaultParameters")
        for row in rows:
            if row["name"] == "sample_on":
                result["sampleEnabled"] = bool(row["value"])
                break
    except osx.ErraSynthError as error:
        missing.append("parameterDefaults")
        info.setdefault("unavailable", {})["parameterDefaults"] = error.code
    if not effect:
        try:
            count = client.sample("zones").get("count")
            if type(count) is not int or count < 0:
                raise osx.ErraSynthError("Missing zone count", "PROTOCOL")
            result["sampleZones"] = count
        except osx.ErraSynthError as error:
            missing.append("sampleZones")
            info.setdefault("unavailable", {})["sampleZones"] = error.code
        if result["sampleEnabled"] is None:
            missing.append("sampleEnabled")
    # Even a factory patch can have sample zones, non-default controls or routes.
    # Never infer provenance, saved state or permission to replace from these.
    result.update(observed=evidence, missing=missing,
                  initialization="unknown" if missing else ("contentObserved" if evidence else "defaultsOnly"),
                  action="inspectBeforeEditing" if missing else "preserveBeforeReplacing",
                  scope="Sequential reads. Defaults alone cannot verify factory init or a saved project.")
    return result


def _first_patch(client, hello):
    caps = hello.get("capabilities", {})
    patch = {"target": "port:%d" % client.port, "preset": hello.get("preset"),
             "capabilities": {k: bool(caps.get(k)) for k in (
                 "saveSnapshot", "wavetableStatus", "wavetableSearch", "waveRank",
                 "waveFrame", "waveFrameEndpoint", "frameBlend", "harmonics", "waveAudition", "lfoShape", "lfoShapes", "strictBatch", "parameterPreview", "physicalUnits", "isolatedAnalysis", "noteGrid", "phraseRender", "routeTrial", "patchTrial", "offerPatch", "waveRecipe", "callbackMeter", "moduleRack", "moduleMeasure")}}
    patch["pluginKind"] = hello.get("pluginKind")
    for key in ("oscillators", "effectChain", "presetEdit", "applyParameterPreview", "previewAudioGuard", "parameterReadback", "rollPhrase"):
        if key in caps:
            patch["capabilities"][key] = caps[key]
    # Some hosts can answer hello while UI-dependent reads each take 15s.
    # Bound only the optional summary. Explicit inspections keep their timeout.
    with osx.initial_read_window(FIRST_READ_SECONDS):
        _read_patch(client, caps, patch)
    if "STALE_INSTANCE" in patch.get("unavailable", {}).values():
        raise osx.ErraSynthError("Instance changed while reading the patch", "STALE_INSTANCE")
    if caps.get("oscillators") is False:
        patch["instrumentOnlyTools"] = sorted(INSTRUMENT_TOOLS)
        patch["workflow"] = [
            "Check effectChain.order, enabled and global bypassed. Process audio from the host.",
            "Use get_status preflight=true and preserve the host project before replacing FX settings.",
            "Use set_parameters strict=true and read back changes." if caps.get("strictBatch")
            else "Check each parameter after editing.",
            "Compare the same host passage before and after editing."]
        patch["shortcuts"] = {"groups": "list_parameters prefixes=[delay_,reverb_]",
                              "routes": "list_modulation_connections",
                              "design": "get_status design=true for chain and shared modulation."}
        return patch
    steps = ["Before replacing work, get_status preflight=true, then save_preset snapshot=true to a new path. Archive pattern and rack separately."
             if caps.get("saveSnapshot") else "Use get_status preflight=true. Preserve existing work before editing. Snapshot unavailable."]
    if caps.get("waveAudition"):
        steps.append("wavetable action=audition with candidates before replacing. Optional wavDir writes float WAVs. Compare renders[0] with 1..3. Apply by auditionId and index only after selection.")
    if caps.get("waveRank"):
        steps.append("wavetable search rank=bright|dark|moving, then load by returned path into oscillator 1..3.")
    if caps.get("waveFrame"):
        steps.append("wave_frame get then preview. Use returned revision for set and read back.")
    if caps.get("applyParameterPreview"):
        steps.append("For edits to an existing sound, set_parameters dryRun=true presetEdit=true. Review changes, then apply_parameter_preview on the same instance with previewId only. On conflict keep the user's edits and read back.")
    if caps.get("previewAudioGuard"):
        steps.append("On PREVIEW_NEEDS_AUDIO nothing was written or queued. Resume processing and ask before applying the same preview. Never auto-retry.")
    if caps.get("parameterReadback"):
        steps.append("If apply returns checkId, let host audio run and use the read-only readback call before saving. Report differences. Never restore them automatically.")
        if caps.get("rollPhrase"):
            steps.append('For A/B on the instrument piano roll add audition={"source":"project"} or {"source":"demo"} to this preview. Optional wavDir writes audio. No host timeline or user rack.')
    elif caps.get("parameterPreview"):
        steps.append("Preview set_parameters with dryRun=true. Check valid and changes before strict=true.")
    if caps.get("strictBatch"):
        steps.append("set_parameters strict=true validates the entire batch before writing.")
    else:
        steps.append("Legacy parameter batches can partially apply. Read back before retrying.")
    if caps.get("presetEdit"):
        steps.append("Use set_parameters presetEdit=true throughout sound design. No automation points. For VST3, process pending host edits first. Read back via get_parameter.")
    steps.append("analyze_preset isolated=true repeats=3 excludes the user rack. Add trackChanges=true for edit diffs. Pass the intact report as compareTo after editing." if caps.get("isolatedAnalysis")
                 else "Read settings first. Offline analysis may interrupt playback.")
    if caps.get("waveRecipe"):
        steps.append("wave_frame recipe previews a key range. Use revision and verify before set.")
    if caps.get("offerPatch"):
        steps.append("With analyze_preset phrase + patchTrial, set offerPatch=true to offer A/B review on the AI page. Wait for the user. Do not apply separately.")
    if caps.get("patchTrial"):
        steps.append("Use analyze_preset phrase + patchTrial for linked knob and route changes without live edits.")
    if caps.get("routeTrial"):
        steps.append("analyze_preset phrase + routeTrial compares a single depth without live edits.")
    if caps.get("phraseRender"):
        steps.append("analyze_preset phrase={notes:[...]} renders continuous notes and tails. Optional wavDir, keepReference then comparePhrase.")
    if caps.get("noteGrid"):
        steps.append("For keyboard coverage use analyze_preset grid={} (15 isolated single notes).")
    if caps.get("callbackMeter"):
        steps.append("performance action=read checks callback timing. Use editTarget before start (resets) or stop.")
    patch["workflow"] = steps
    patch["shortcuts"] = {"groups": "list_parameters prefixes=[osc_1_,filter_1_] or get_parameter names=[...]",
                          "routes": "list_modulation_connections", "styles": PRESET_STYLES,
                          "design": "Respect edit limits and the musical role. Read errasynth://guide/design or --guide design. Use get_status design=true for signal paths and shared modulation.",
                          "writes": "set_parameters returns applied name/value pairs without an ok flag."}
    return patch


def _read_examples(caps):
    # Only surface requests that work on the selected engine. No implicit writes.
    examples = {"preflight": {"tool": "get_status", "stdin": {"preflight": True}}}
    if caps.get("waveAudition"):
        examples["audition"] = {"tool": "wavetable", "stdin": {
            "action": "audition", "oscillator": 1, "candidates": [{"harmonics": [1]}]}}
    if caps.get("phraseRender"):
        examples["phrase"] = {"tool": "analyze_preset", "stdin": {"phrase": {"units": "beats", "bpm": 120,
            "notes": [{"note": 36, "start": 0, "length": .25, "velocity": 100},
                      {"note": 36, "start": .5, "length": 1, "velocity": 90}], "tailSeconds": .5}}}
    if caps.get("noteGrid"):
        examples["keyboard"] = {"tool": "analyze_preset", "stdin": {"grid": {}}}
    return examples


def _discovery(cli=False, minimal=False):
    diagnostics = Counter(cardsSeen=0, probes=0)
    found = osx.discover(clean_stale=False, diagnostics=diagnostics)
    if not cli:
        # Remember identities even when the instance is replaced between
        # discovery and the first tool call. Do not rebind unanswered ports.
        by_pid = {}
        for item in found:
            by_pid.setdefault(item.pid, []).append(item.info.get("instanceId"))
        with _clients_lock:
            _clients.clear()
            if len(found) == 1 and (identity := found[0].info.get("instanceId")):
                _target_ids["newest"] = identity
                _edit_ids.setdefault("auto", identity)
            else:
                _target_ids.pop("newest", None)
                if len(found) > 1:
                    _edit_ids.setdefault("auto", "")
            for item in found:
                if identity := item.info.get("instanceId"):
                    _target_ids["port:%d" % item.port] = identity
                    _edit_ids.setdefault("port:%d" % item.port, identity)
                    if len(by_pid[item.pid]) == 1:
                        _target_ids["pid:%d" % item.pid] = identity
                        _edit_ids.setdefault("pid:%d" % item.pid, identity)
    cards = []
    for item in found:
        hello = item.info
        card = {"pluginKind": hello.get("pluginKind"), "port": item.port, "pid": item.pid, "preset": hello.get("preset", ""),
                "version": hello.get("version", ""), "instanceId": hello.get("instanceId"),
                "capabilities": {k: bool(hello.get("capabilities", {}).get(k))
                                 for k in ("strictBatch", "parameterPreview", "presetEdit", "applyParameterPreview", "previewAudioGuard", "parameterReadback", "physicalUnits", "callbackMeter", "moduleRack", "moduleMeasure", "waveRank", "waveFrame", "waveFrameEndpoint", "frameBlend",
                                           "waveAudition", "noteGrid", "phraseRender", "rollPhrase", "routeTrial", "patchTrial", "offerPatch", "waveRecipe", "saveSnapshot")},
                "target": "port:%d" % item.port,
                "editTarget": osx.edit_target(item.port, hello.get("instanceId"))}
        if hello.get("code") == "TOO_MANY_CLIENTS":
            card["busy"] = True
        cards.append(card)
    result = {"bridgeVersion": SERVER_VERSION, "instances": cards, "count": len(cards)}
    current = None
    if not cli and cards:
        result["instanceDir"] = osx.instance_dir()
        if not minimal and len(cards) == 1:
            try:
                current = get_client().port
            except osx.ErraSynthError:
                pass
        for card in cards:
            card["current"] = card["port"] == current
    if draft.worker_path():
        result["offlineDraft"] = draft_guide(cli)
    if not cards:
        if diagnostics["probes"]:
            summary = "No usable hello reply during discovery. "
        elif diagnostics["cardsSeen"] or diagnostics["unreadableDirs"]:
            summary = "No usable local registration could be read. "
        else:
            summary = "No local registration was visible. "
        if osx.registration_root_mismatch():
            diagnostics["profilePathMismatch"] = 1
            summary += PROFILE_HINT
        result.update(state="no_instance", diagnostics=dict(diagnostics), next=summary + LOCAL_HINT)
        if "offlineDraft" in result:
            result["next"] += " For a new sound only, with user consent, use offlineDraft."
    elif len(cards) > 1:
        result.update(state="choose", next="Verify version, pluginKind, preset and port. Pass editTarget as instance for each MCP edit, or reuse CLI sessionArgs. Never select by recency.")
    else:
        card = cards[0]
        if card.get("busy"):
            result.update(state="busy", next="Close an unused Bridge connection, then retry discovery.")
        elif not card["instanceId"]:
            result.update(state="legacy", next="No instance ID. Use get_status in MCP to inspect, or update the synth for pinned CLI sessions.")
        elif not cli and not minimal and current != card["port"]:
            result.update(state="verify", next="Configured target unavailable or changed. Check the requested port before editing.")
        elif minimal:
            result.update(state="listed", next="Read get_status for the selected port.")
        else:
            result.update(state="ready", next="Verify the preset and target. Reuse this session for subsequent calls.")
            try:
                with osx.Client(card["port"]) as client:
                    client.expected_instance_id = card["instanceId"]
                    result["patch"] = _first_patch(client, found[0].info)
                if result["patch"].get("unavailable"):
                    result.update(state="partial", next=PARTIAL_HINT)
            except (OSError, osx.ErraSynthError):
                result.update(state="retry", next="Target unavailable. Repeat discovery before editing.")
    if result["state"] == "legacy":
        result["usage"] = "Read only. Use MCP get_status for inspection. Update the plug-in before editing."
    elif result["state"] == "busy":
        result["usage"] = result["next"]
    elif cli:
        if cards:
            result["usage"] = "Verify target. Run its sessionArgs alone for patch and workflow, or append --help for examples, --describe TOOL or --guide frames. Pass TOOL --stdin with a JSON object. Check exit code 0 for success, not an ok field."
        if result["state"] == "ready" and result["patch"]["capabilities"].get("oscillators") is False:
            result["example"] = {"tool": "readout", "stdin": {"name": "effect_chain_order"}}
            result["usage"] = "Verify FX target. Run sessionArgs with --help or append TOOL --stdin with a JSON object."
        elif result["state"] == "ready" and result["patch"]["capabilities"]["waveRank"]:
            result["example"] = {"tool": "wavetable", "stdin": {"action": "search", "rank": "moving", "limit": 5}}
        for card in cards:
            if card["instanceId"] and not card.get("busy"):
                card["sessionArgs"] = ["--session", str(card["port"]), card["instanceId"]]
    elif cards:
        result["usage"] = "Use target for reads, editTarget for writes. Re-select after any identity change."
    return result


def tool_list_instances(args: dict) -> str:
    return _as_text(_discovery(minimal=bool(args.get("no_current"))))


def tool_get_status(args: dict) -> str:
    client = get_client()
    info = client.hello()
    info["instanceDir"] = osx.instance_dir()
    info["current"] = {"pid": info.get("pid"), "port": client.port}
    # Keep the old key: it is in prompts and scripts already. `instances` is the
    # one to use now - it carries every instance, including this one.
    live = live_instances()
    for i in live:
        i["current"] = (i["port"] == client.port)
    info["instances"] = live
    info["otherInstances"] = [{"pid": i["pid"], "port": i["port"]}
                              for i in live if i["port"] != client.port]
    caps = info.get("capabilities", {})
    info["target"] = "port:%d" % client.port
    design = args.get("design", False)
    preflight = args.get("preflight", False)
    if not isinstance(preflight, bool):
        raise osx.ErraSynthError("preflight must be boolean", "BAD_ARGUMENT")
    if not isinstance(design, bool):
        raise osx.ErraSynthError("design must be boolean", "BAD_ARGUMENT")
    if design:
        info["design"] = {
            "scope": "Sequential live reads. Base frames and configured paths cannot prove movement or sound. "
                     "Use readout for driven frames, optionally windowMs=1500 during playback. Inspect bypass separately from nonzero depth (active). Check unavailable before editing.",
            "guide": "errasynth://guide/design",
        }
        if caps.get("oscillators") is False:
            info["design"] = {"scope": "Sequential reads of configured effects and routes. Verify audio in the host."}
    _read_patch(client, caps, info, design)
    if design or preflight:
        info["preflight"] = _preflight(client, caps, info)
    info["feedback"] = feedback_levels(caps)
    info["guide"] = {
        "resources": list(guide_text()),
        "source": "wavetable search -> load using returned relative path and oscillator 1..3. "
                  "A single frame cannot morph. Init is not guaranteed to be a sine.",
        "motion": "Choose voice, osc_1_wave_frame or FX by timing. Check shared routes and design.fxChecks "
                  "when available. Wiring does not edit curve points.",
        "start": "For a variation keep routes. For a new sound save_preset(snapshot=true) to a fresh .errasynth path "
                 "and archive pattern separately. reset_parameters is not a full init. "
                 "Verify oscillators, routes and pattern after importing a chosen Default.",
        "measure": "watch tracks parameters. analyze_preset measures an offline note. "
                   "Compare repeated fixed performances. Use fullPeak for short hits if present.",
        "live": ("listen captures the plugin output while playing. Check frames, signalDetected, "
                 "ended and dropped. Avoid concurrent offline renders."
                 if info["feedback"]["liveCapture"] else "No live capture here. For the live signal use REC > OUT or host recording."),
        "nativeListen": caps.get("listen", "audioListeners" in info),
        "tableReadback": bool(caps.get("wavetableStatus")),
    }
    if caps.get("oscillators") is False:
        info["instrumentOnlyTools"] = sorted(INSTRUMENT_TOOLS)
        info["guide"] = {"library": "wavetable action=search is read-only. Select an instrument for editing.",
                         "source": "Feed audio from the host. Inspect effectChain and bypass first.",
                         "motion": "Check design.fxChecks when available, modulation routes and destination readout.",
                         "start": "Use list_parameters prefixes=[delay_,reverb_] to inspect ranges.",
                         "measure": "Compare the same input passage in the host."}
    if caps.get("strictBatch"):
        info["guide"]["batch"] = "Use set_parameters strict=true to preflight all controls and group undo."
    if caps.get("presetEdit"):
        info["guide"]["presetEdit"] = "Use set_parameters presetEdit=true throughout sound design. Read via get_parameter. Host automation can override."
    if caps.get("parameterReadback"):
        info["guide"]["readback"] = "After applying, let host audio run, then get_parameter with checkId on the same editTarget. Before saving, review changed values with the user. No automatic retries."
    if caps.get("applyParameterPreview"):
        info["guide"]["preview"] = "For existing sounds use set_parameters dryRun=true presetEdit=true. Review changes, then apply_parameter_preview with the same editTarget and previewId. If stale, preserve manual edits and read back."
        if caps.get("previewAudioGuard"):
            info["guide"]["previewAudioGuard"] = "PREVIEW_NEEDS_AUDIO made no change. Resume processing and ask again. Only use allowStoppedAudio with explicit permission to edit while processing is stopped."
        if caps.get("rollPhrase"):
            info["guide"]["editAudition"] = "Add audition with source project or demo to this preview for isolated A/B. Use wavDir for audio. Host automation is visible only after delivery, so process pending edits first."
    elif caps.get("parameterPreview"):
        info["guide"]["preview"] = "Use set_parameters dryRun=true for before/after. Check valid and errors."
    if caps.get("physicalUnits"):
        info["guide"]["physical"] = "Read physical for units. value/min/max/default are raw. Write unit objects via set_parameters."
    if caps.get("callbackMeter"):
        info["guide"]["performance"] = "Read by default. Use editTarget before start (resets) or stop."
    if caps.get("moduleRack"):
        info["guide"]["modules"] = "List installed Faust effects and rack first. Only load trusted keys on request. Set by moduleId and exact address. Offline instrument analysis excludes this rack."
    if caps.get("moduleMeasure"):
        info["guide"]["moduleMeasure"] = "modules action=measure moduleId=ID: tone for harmonics and gain, noise for bands, note for instrument. Optional wavDir for matched A/B. No other rack modules or modulation."
    if caps.get("frameBlend"):
        info["guide"]["motion"] += " Optional osc_1_frame_blend=1 for narrow sweeps with spectral_morph_type=0. Opposite phases can cancel."
    if caps.get("waveFrame"):
        info["guide"]["edit"] = "wave_frame get position=0, preview partials, then set with revision. Positions 0..%d." % (256 if caps.get("waveFrameEndpoint") else 255)
    if caps.get("waveRank") and caps.get("oscillators") is not False:
        info["guide"]["search"] = "wavetable search rank=bright, dark or moving compares waveform spectra."
    if caps.get("offerPatch"):
        info["guide"]["offerPatch"] = "Add offerPatch=true to phrase + patchTrial. When pending, direct the user to AI for A/B and wait. Never write the proposed changes."
    if caps.get("patchTrial"):
        info["guide"]["patchTrial"] = ("Compare a single idea using phrase plus patchTrial. Read exact base values "
            "and design.connections. Pass parameters [{name,from,value}] and/or routes [routeTrial objects]. "
            "Check sharedBySlot. No live writes. To judge tone compare the matched pair.")
    if caps.get("routeTrial"):
        info["guide"]["routeTrial"] = "Use analyze_preset phrase + routeTrial. Copy slot, source, destination and fromAmount from design.connections, set amount to test depth. Inspect fxChecks and sharedSources first."
    if caps.get("waveRecipe"):
        info["guide"]["recipe"] = "Use wave_frame preview, revision, position and recipe={endPosition:255,steps:[{op:scale,band:even,gain:1,endGain:0.2}]}. Both ends must be keys."
    if caps.get("phraseRender"):
        info["guide"]["phrase"] = "analyze_preset phrase={notes:[{note:36,start:0,length:1,velocity:100}]}. keepReference=true returns referenceId. After editing repeat phrase with comparePhrase=referenceId, wavDir for matched A/B."
    if caps.get("noteGrid"):
        info["guide"]["grid"] = "analyze_preset grid={} for notes 36..84 in octaves at MIDI velocities 40,80,120. Optional wavDir or raw=true."
    if caps.get("waveAudition"):
        info["guide"]["audition"] = "wavetable audition candidates=[{harmonics:[1]}] with optional wavDir. Original is 0. Apply selected index with auditionId, or leave unchanged."
    if caps.get("harmonics"):
        info["guide"]["create"] = "wavetable generate with harmonics=[1] for sine; add endHarmonics=[1,0.5,0.25] for a morph."
    if caps.get("lfoShape"):
        info["guide"]["curve"] = "lfo_shape preview before set. [phase,level,power] uses 0 low, 1 high."
    return _as_text(info)


PRESET_STYLES = ["Bass", "Keys", "Pad", "Percussion", "Sequence", "SFX", "Experiment", "Template", "Lead"]


def tool_hint(name, names):
    hints = {"list_modulations": "list_modulation_connections", "set_parameter": "set_parameters",
             "render_preset": "analyze_preset", "listen": "analyze_preset"}
    suggestions = difflib.get_close_matches(str(name), names, n=2, cutoff=0.55)
    if hints.get(name) in names:
        suggestions = [hints[name]]
    return "Unavailable tool %r. " % name + ("Try " + ", ".join(suggestions) + "." if suggestions else
                                            "Check the available tools before retrying.")


def tool_list_parameters(args: dict) -> str:
    client = get_client()
    prefix = args.get("prefix") or None
    if "prefixes" in args:
        prefixes = args["prefixes"]
        if "prefix" in args:
            raise osx.ErraSynthError("Specify either prefix or prefixes", "BAD_ARGUMENT")
        params = client.schema_groups(prefixes)
    else:
        params = client.schema(prefix)
    if args.get("names_only"):
        return _as_text([p["name"] for p in params])
    if args.get("values", True) is False:
        for p in params:
            for field in ("value", "physical", "freeRateActive", "currentLabel", "hz"):
                p.pop(field, None)
    return _as_text({"count": len(params), "parameters": params})


def tool_get_parameter(args: dict) -> str:
    client = get_client()
    if "checkId" in args:
        if set(args) - {"checkId", "instance"}:
            raise osx.ErraSynthError("Pass checkId alone on the original instance.", "BAD_ARGUMENT")
        return _as_text(client.check_parameter_edit(args["checkId"]))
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
        raise osx.ErraSynthError("'values' must be an object of name -> value", "BAD_ARGUMENT")
    if set(args) - {"values", "strict", "dryRun", "presetEdit", "instance", "audition"}:
        raise osx.ErraSynthError("Unexpected argument. Use dryRun=true to preview.", "BAD_ARGUMENT")
    if "audition" in args:
        options = args["audition"]
        if (args.get("dryRun") is not True or args.get("presetEdit") is not True
                or not isinstance(options, dict) or options.keys() - {"source", "wavDir", "tailSeconds"}
                or options.get("source") not in ("project", "demo")):
            raise osx.ErraSynthError("Audition requires dryRun=true, presetEdit=true and source project or demo.", "BAD_ARGUMENT")
        caps = client.hello().get("capabilities", {})
        if not all(caps.get(k) is True for k in ("rollPhrase", "applyParameterPreview", "patchTrial", "phraseRender")):
            raise osx.ErraSynthError("This instance cannot audition an edit. No controls written.", "UNSUPPORTED")
    if "dryRun" in args or "presetEdit" in args:
        result = client.batch_reply(values, strict=args.get("strict", False), dry_run=args.get("dryRun", False),
                                    preset_edit=args.get("presetEdit", False))
        if args.get("dryRun") and result.get("valid") and "audition" in args:
            if not result.get("previewId"):
                raise osx.ErraSynthError("Missing previewId. No controls written.", "PROTOCOL")
            result["audition"] = feedback.audition_edit(client, result["changes"], options)
        if args.get("dryRun") and result.get("valid") and result.get("previewId"):
            apply_args = {"previewId": result["previewId"],
                          "instance": osx.edit_target(client.port, client.expected_instance_id)}
            result["next"] = {"tool": "apply_parameter_preview", "arguments": apply_args}
        return _as_text(result if args.get("dryRun") else result["applied"])
    return _as_text(client.set_many(values, strict=args.get("strict", False)))


def tool_apply_parameter_preview(args: dict) -> str:
    if set(args) - {"previewId", "instance", "allowStoppedAudio"}:
        raise osx.ErraSynthError("Use the original previewId. Do not resend values.", "BAD_ARGUMENT")
    client = get_client()
    result = client.apply_parameter_preview(_require(args, "previewId"),
                                            allow_stopped_audio=args.get("allowStoppedAudio", False))
    if result.get("checkId"):
        result["readbackHint"] = ("After audio runs and before saving, use readback on this instance. "
                                  "Report differences and keep the user's changes. Never auto-reapply.")
        result["readback"] = {
            "tool": "get_parameter",
            "arguments": {"instance": osx.edit_target(client.port, client.expected_instance_id),
                          "checkId": result["checkId"]},
        }
    return _as_text(result)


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
        raise osx.ErraSynthError("give at least one of amount / power / bipolar / stereo / bypass",
                                 "BAD_ARGUMENT")
    return _as_text(client.mod_set(_require(args, "source"), _require(args, "destination"), **fields))


def tool_disconnect_modulation(args: dict) -> str:
    return _as_text(get_client().mod_disconnect(_require(args, "source"), _require(args, "destination")))


def tool_import_preset(args: dict) -> str:
    client = get_client()
    path = _require(args, "path")
    if not os.path.isfile(path):
        raise osx.ErraSynthError("no such file: %s" % path, "NOT_FOUND")
    reply = client.import_preset(path)
    if not reply.get("ok"):
        raise _reply_error(reply, "import failed")
    return _as_text(reply)


def tool_get_preset_name(_args: dict) -> str:
    return _as_text({"preset": get_client().preset()})


# Minimum differences for reporting a trend. These are engineering guards,
# not hearing thresholds or estimates of statistical significance.
AB_FLOORS = {"centroidHz": 10.0, "bandwidthHz": 10.0, "peakDb": 0.5,
             "rmsDb": 0.5, "attackMs": 2.0, "crest": 0.1, "sideToMidDb": 0.5, "correlation": 0.02}


def compare_reports(before, after):
    for key in ("settings", "repeats", "renderer", "bpm", "sampleRate", "includesUserRack", "instanceId"):
        if key not in before or after.get(key) != before[key]:
            raise osx.ErraSynthError("A/B mismatch: " + key, "BAD_ARGUMENT")
    if before.get("signal") == "none" or after.get("signal") == "none":
        return {"status": "no_signal", "metrics": {}}
    if before.get("signal") != "all" or after.get("signal") != "all":
        return {"status": "inconclusive", "reason": "intermittent or unknown signal", "metrics": {}}
    metrics = {}
    for key, floor in AB_FLOORS.items():
        a, b = before["metrics"].get(key), after["metrics"].get(key)
        if a is None or b is None:
            continue
        for row in (a, b):
            if (not isinstance(row, dict) or not all(type(row.get(k)) in (int, float)
                    and math.isfinite(row[k]) for k in ("min", "median", "max"))
                    or not row["min"] <= row["median"] <= row["max"]):
                raise osx.ErraSynthError("Invalid metric: " + key, "BAD_ARGUMENT")
        delta = b["median"] - a["median"]
        gap = max(b["min"] - a["max"], a["min"] - b["max"])
        spread = max(a["max"] - a["min"], b["max"] - b["min"])
        clear = gap >= floor and abs(delta) > spread
        # The analyzer also returns -120 when mid or side is undefined.
        if key == "sideToMidDb" and min(a["min"], b["min"]) <= -120:
            clear = False
        metrics[key] = {"status": "clear_change" if clear else "inconclusive",
                        "medianDelta": delta, "before": [a["min"], a["max"]],
                        "after": [b["min"], b["max"]]}
    return {"metrics": metrics, "guidance": "Interpret each metric separately. Overlap or small changes are inconclusive. No judgement of taste or statistical confidence."}


def comparison_args(args, baseline, client):
    if (not isinstance(baseline, dict) or baseline.get("renderer") != "isolated"
            or baseline.get("includesUserRack") is not False or baseline.get("warmupDiscarded") is not True
            or baseline.get("repeats") not in (3, 5) or not isinstance(baseline.get("metrics"), dict)
            or not isinstance(baseline.get("settings"), dict) or not baseline.get("instanceId")
            or baseline["instanceId"] != client.hello().get("instanceId")
            or baseline.get("sampleRate") is None or baseline.get("bpm") is None or "path" in args):
        raise osx.ErraSynthError("Use an isolated repeated report from this instance without a path", "BAD_ARGUMENT")
    settings = baseline["settings"]
    if (set(settings) != {"note", "velocity", "seconds", "isolated"} or settings["isolated"] is not True
            or type(settings["note"]) is not int or not 0 <= settings["note"] <= 127
            or type(settings["velocity"]) not in (int, float) or not 0 <= settings["velocity"] <= 1
            or type(settings["seconds"]) not in (int, float) or not 0.05 <= settings["seconds"] <= 5):
        raise osx.ErraSynthError("Invalid A/B performance settings", "BAD_ARGUMENT")
    matched = dict(settings, repeats=baseline["repeats"])
    for key, value in matched.items():
        if key in args and (type(args[key]) is bool and key != "isolated" or args[key] != value):
            raise osx.ErraSynthError("A/B mismatch: " + key, "BAD_ARGUMENT")
    return dict(args, **matched)


def tool_analyze_preset(args: dict) -> str:
    # Offline measurements complement live capture.
    client = _instrument_client()
    if "phrase" in args:
        return _as_text(feedback.render_phrase(client, args))
    if {"keepReference", "comparePhrase", "routeTrial", "patchTrial", "offerPatch"} & args.keys():
        raise osx.ErraSynthError("Trials and reference options require phrase", "BAD_ARGUMENT")
    if "grid" in args:
        return _as_text(feedback.note_grid(client, args))
    if "raw" in args or "wavDir" in args:
        raise osx.ErraSynthError("raw and wavDir require grid", "BAD_ARGUMENT")
    baseline = args.get("compareTo")
    if "compareTo" in args:
        args = comparison_args(args, baseline, client)
    tracked = bool(baseline and ("patchState" in baseline or "reportId" in baseline))
    track = args.get("trackChanges", tracked)
    if type(track) is not bool or (baseline and track != tracked):
        raise osx.ErraSynthError("Use trackChanges=true on the baseline and reuse that report", "BAD_ARGUMENT")
    goals = args.get("directions", {})
    if (not isinstance(goals, dict) or ("directions" in args and not baseline)
            or any(k not in AB_FLOORS or v not in ("higher", "lower") for k, v in goals.items())):
        raise osx.ErraSynthError("Use directions with compareTo and supported metrics, higher or lower", "BAD_ARGUMENT")
    path = args.get("path")
    if path and not os.path.isfile(path):
        raise osx.ErraSynthError("no such file: %s" % path, "NOT_FOUND")

    repeats = args.get("repeats", 1)
    if type(repeats) is not int or repeats not in (1, 3, 5):
        raise osx.ErraSynthError("repeats must be 1, 3 or 5", "BAD_ARGUMENT")
    settings = dict(seconds=float(args.get("seconds", 2.0)), note=int(args.get("note", 60)),
                    velocity=float(args.get("velocity", 0.8)))
    if args.get("isolated", False):
        if path or args["isolated"] is not True:
            raise osx.ErraSynthError("isolated=true requires the loaded patch", "BAD_ARGUMENT")
        settings["isolated"] = True
    if repeats > 1 and not 0.05 <= settings["seconds"] <= 5:
        raise osx.ErraSynthError("repeated measurements require 0.05..5 seconds", "BAD_ARGUMENT")

    def measure(import_path=None):
        reading = client.analyze(path=import_path, **settings)
        if not reading.get("ok"):
            raise _reply_error(reading, "analysis failed")
        return reading

    identity = client.hello().get("instanceId") if repeats > 1 and settings.get("isolated") else None
    if track:
        if not settings.get("isolated") or repeats == 1:
            raise osx.ErraSynthError("Tracking requires isolated=true and repeats=3 or 5", "BAD_ARGUMENT")
        state, defaults = feedback.capture(client, identity)
        if baseline:
            feedback.validate_baseline(baseline, state)
    first = measure(path)
    if repeats == 1:
        return _as_text(first)
    # Discard the first render after a change. Never reimport between trials.
    trials = [measure() for _ in range(repeats)]
    stats = {}
    for key in ("fullPeak", "fullRms", "peakDb", "rmsDb", "centroidHz", "attackMs",
                "bandwidthHz", "sideToMidDb", "correlation", "crest"):
        values = [t.get(key) for t in trials]
        if all(type(x) in (float, int) and math.isfinite(x) for x in values):
            stats[key] = {"median": statistics.median(values), "min": min(values), "max": max(values)}
    for trial in trials:
        if any(trial.get(k) != first.get(k) for k in ("sampleRate", "renderer", "bpm", "includesUserRack")):
            raise osx.ErraSynthError("Measurement conditions changed; repeat after playback settles", "PATCH_BUSY")
    if track and feedback.capture(client, identity)[0] != state:
        raise osx.ErraSynthError("Patch changed during analysis. Retry when editing stops.", "PATCH_BUSY")
    if identity and client.hello().get("instanceId") != identity:
        raise osx.ErraSynthError("Instance changed during measurement", "NO_INSTANCE")
    peaks = stats.get("fullPeak")
    signal = ("unknown" if not peaks else "none" if peaks["max"] < 1e-5 else
              "all" if peaks["min"] >= 1e-5 else "mixed")
    report = {"ok": True, "level": 2, "settings": settings, "warmupDiscarded": True,
              "repeats": repeats, "metrics": stats, "sampleRate": first.get("sampleRate"),
              "signal": signal, "instanceId": identity,
              "renderer": first.get("renderer", "live"), "bpm": first.get("bpm"),
              **({k: first[k] for k in ("includesUserRack", "excludedUserModules") if k in first}),
              "guidance": "Compare matched settings and variation. Audition subjective changes."}
    if track:
        report["patchState"] = state
        report["reportId"] = feedback.report_id(report)
    if baseline:
        comparison = compare_reports(baseline, report)
        feedback.add_feedback(comparison, goals, baseline, report)
        if track:
            comparison["changes"] = feedback.diff(baseline["patchState"], state, defaults)
        report["comparison"] = comparison
    return _as_text(report)


def tool_export(args: dict) -> str:
    """Render once and write the wav + preset + sidecar that make it portable."""
    wav = _require(args, "wav")
    if type(args.get("overwrite", False)) is not bool:
        raise osx.ErraSynthError("overwrite must be boolean", "BAD_ARGUMENT")
    reply = _instrument_client().export(
        wav,
        preset=args.get("preset"),
        json_path=args.get("json_path"),
        overwrite=bool(args.get("overwrite", False)),
        seconds=float(args.get("seconds", 2.0)),
        note=int(args.get("note", 60)),
        velocity=float(args.get("velocity", 0.8)),
        genome=args.get("genome"),
    )
    # `ok` is false only when the preset half failed after the wav landed: the
    # render is real and worth keeping, so this is reported rather than thrown
    # away. The agent sees the three paths and which one is missing.
    return _as_text(reply)


def tool_wave_frame(args: dict) -> str:
    opts = dict(args)
    target = opts.pop("instance", None)
    if opts.get("op") == "set" and (not isinstance(target, str) or parse_instance_spec(target)[0] != "port"):
        raise osx.ErraSynthError("pin instance='port:PORT@ID' before writing", "BAD_ARGUMENT")
    _require(opts, "position")
    _require(opts, "oscillator")
    return _as_text(_instrument_client(target).wave_frame(**opts))


def tool_lfo_shape(args: dict) -> str:
    # Several clients use the wavetable spelling. Accept an unambiguous read
    # only. Never turn a mistyped edit into a successful default read.
    if "action" in args and (args["action"] != "get" or "op" in args):
        raise osx.ErraSynthError("Use op=get, preview or set for lfo_shape. Omit action.", "BAD_ARGUMENT")
    op = args.get("op", "get")
    if op not in ("get", "preview", "set") or (op == "get" and "points" in args):
        raise osx.ErraSynthError("For LFO points specify op=preview or op=set.", "BAD_ARGUMENT")
    if op == "set" and parse_instance_spec(args.get("instance"))[0] != "port":
        raise osx.ErraSynthError("pin instance='port:PORT@ID' before writing", "BAD_ARGUMENT")
    return _as_text(get_client(args.get("instance")).lfo_shape(
        _require(args, "lfo"), op, args.get("points"), args.get("smooth", False)))


def tool_wavetable(args: dict) -> str:
    """UI oscillator numbers here, zero-based indices only on the wire."""
    action = args.get("action", "status")
    if action not in ("status", "search", "load", "save", "generate", "audition", "apply"):
        raise osx.ErraSynthError("unknown wavetable action", "BAD_ARGUMENT")
    if action in ("load", "save", "generate", "audition", "apply"):
        target = args.get("instance")
        if not isinstance(target, str) or parse_instance_spec(target)[0] != "port":
            raise osx.ErraSynthError("Pass editTarget from list_instances before writing", "BAD_ARGUMENT")
        osc = _require(args, "oscillator")
        if type(osc) is not int or osc not in (1, 2, 3):
            raise osx.ErraSynthError("oscillator must be 1, 2 or 3", "BAD_ARGUMENT")
    client = get_client(args.get("instance"))
    if action == "status":
        return _as_text({"oscillators": client.oscillator_status()})
    library = args.get("library", "errasynth")
    if action == "search":
        return _as_text(client.wavetable_search(args.get("query", ""), library=library,
                        path=args.get("path"), offset=args.get("offset", 0), limit=args.get("limit", 8),
                        rank=args.get("rank")))
    caps = client.hello().get("capabilities", {})
    if caps.get("oscillators") is False:
        raise osx.ErraSynthError("FX supports wavetable search only", "UNSUPPORTED")
    if action == "save":
        if library != "errasynth":
            raise osx.ErraSynthError("save writes to the errasynth library only", "BAD_ARGUMENT")
        return _as_text(client.library("wavetable_save", slot=osc-1, name=args.get("name")))
    if action in ("audition", "apply"):
        if not caps.get("waveAudition"):
            raise osx.ErraSynthError("Engine does not support isolated auditions", "UNSUPPORTED")
        allowed = ({"candidates", "wavDir", "note", "seconds", "velocity"} if action == "audition"
                   else {"auditionId", "index"})
        if args.keys() - allowed - {"action", "instance", "oscillator"}:
            raise osx.ErraSynthError("Unexpected audition or apply option", "BAD_ARGUMENT")
        if action == "audition":
            options = {key: args[key] for key in allowed if key in args}
            _require(options, "candidates")
            result = client.call(cmd="analyzeIsolated", slot=osc-1, timeout=90, **options)
            if not result.get("auditionId") or not result.get("renders"):
                raise osx.ErraSynthError("No audition returned", "PROTOCOL")
            result["guide"] = ("0 is original. Compare raw levels and timbre. Random phases may vary. "
                               "Keep original by doing nothing. Apply a chosen index with this auditionId "
                               "on the same oscillator. On stale state audition again.")
            return _as_text(result)
    tables = client.oscillator_status(caps)
    if not tables:
        raise osx.ErraSynthError("Select an instrument port to edit oscillators", "UNSUPPORTED")
    before = tables[osc-1]
    if action == "apply":
        result = client.call(cmd="library", action="wavetable_apply", slot=osc-1,
                             auditionId=_require(args, "auditionId"), index=_require(args, "index"))
    elif action == "generate":
        result = client.generate_harmonics(osc, _require(args, "harmonics"),
                                           args.get("endHarmonics"), args.get("frames"), args.get("name"))
    else:
        path = _require(args, "path")
        if not path or path.startswith(("/", "\\")) or ":" in path or ".." in path.replace("\\", "/").split("/"):
            raise osx.ErraSynthError("Use a relative path returned by search", "BAD_ARGUMENT")
        result = client.library("wavetable_load", library=library, path=path, slot=osc-1)
    result["oscillator"] = osc
    try:
        after = client.oscillator_status()[osc-1]
        result["readback"] = after
        old, new = before.get("renderId"), after.get("renderId")
        result["renderChanged"] = old != new if old and new else None
    except osx.ErraSynthError as error:
        result["readbackError"] = str(error)
        result["renderChanged"] = None
    return _as_text(result)


def tool_library(args: dict) -> str:
    """Browse and load the four on-disk libraries, and write tables back."""
    action = str(args.get("action") or "list").lower()
    library = str(args.get("library") or "errasynth").lower()

    if action in ("wavetable_load", "preset_read") and not args.get("path"):
        raise osx.ErraSynthError(
            "library action=%s needs 'path' (a path relative to the library root, "
            "as the wavetables listing returns)" % action, "BAD_ARGUMENT")

    reply = get_client().library(
        action, library=library,
        path=args.get("path"),
        slot=None if args.get("slot") is None else int(args["slot"]),
        name=args.get("name"),
    )
    return _as_text(reply)


def tool_sample(args: dict) -> str:
    """Measure one audio file, or cut it into a playable zone kit."""
    action = str(args.get("action") or "info").lower()
    path = args.get("path")

    if action in ("info", "slice"):
        if not path:
            raise osx.ErraSynthError(
                "sample action=%s needs 'path' - an absolute path, or one relative "
                "to the process working directory" % action, "BAD_ARGUMENT")
        # The plugin resolves a relative path against *its own* working
        # directory, which for a DAW instance is not the agent's. Checking here
        # turns a confusing "no such file" from the server into a NOT_FOUND that
        # names the path the caller actually passed.
        if not os.path.isfile(path):
            raise osx.ErraSynthError("no such file: %s" % path, "NOT_FOUND")

    reply = get_client().sample(
        action,
        path=path,
        first_key=None if args.get("first_key") is None else int(args["first_key"]),
        max_keys=None if args.get("max_keys") is None else int(args["max_keys"]),
        sensitivity=None if args.get("sensitivity") is None else float(args["sensitivity"]),
        force=args.get("force"),
        one_per_sound=args.get("one_per_sound"),
        sound_merge_db=None if args.get("sound_merge_db") is None
                        else float(args["sound_merge_db"]),
    )
    return _as_text(reply)


def tool_transcribe(args: dict) -> str:
    """Audio file -> notes on the piano roll. Slow: it decodes the whole file."""
    path = _require(args, "path")
    if not os.path.isfile(path):
        raise osx.ErraSynthError("no such file: %s" % path, "NOT_FOUND")

    reply = get_client().transcribe(
        path,
        bpm=None if args.get("bpm") is None else float(args["bpm"]),
        max_seconds=None if args.get("max_seconds") is None else float(args["max_seconds"]),
        start_seconds=None if args.get("start_seconds") is None
                      else float(args["start_seconds"]),
        merge_harmonics=args.get("merge_harmonics"),
        require_onset=args.get("require_onset"),
        frame_threshold=None if args.get("frame_threshold") is None
                        else float(args["frame_threshold"]),
        onset_threshold=None if args.get("onset_threshold") is None
                        else float(args["onset_threshold"]),
        clear=args.get("clear"),
    )
    return _as_text(reply)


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
    client = _instrument_client()
    note = int(_require(args, "note"))
    velocity = float(args.get("velocity", 0.8))
    duration = float(args.get("duration", 1.0))
    channel = int(args.get("channel", 1))

    client.note_on(note, velocity, channel)
    #  Same rule as the CLI: the `note` command has no duration, so the release
    #  belongs to whoever is holding. Done in a finally because a hold that is
    #  abandoned halfway is worse than no hold at all - the note rings on a patch
    #  whose release is long, and reads as a hung synth.
    try:
        if duration > 0:
            time.sleep(duration)
    finally:
        if duration > 0:
            try:
                client.note_off(note, channel)
            except Exception:
                pass
    return _as_text({"note": note, "velocity": velocity, "heldSeconds": duration})


def tool_all_notes_off(_args: dict) -> str:
    return _as_text(_instrument_client().all_notes_off())


def tool_pattern(args: dict) -> str:
    """The piano roll's note pattern, one tool with an action.

    One tool rather than five because the pattern is one object and the actions
    are read / replace / clear / round-trip / export - a model that has found the
    pattern should not also have to find four more names for it.
    """
    client = _instrument_client()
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
                    raise osx.ErraSynthError("a note must be an object or an array", "BAD_ARGUMENT")
        return _as_text(client.pattern_set(notes=notes,
                                           length=args.get("length"),
                                           swing=args.get("swing"),
                                           units=units))

    raise osx.ErraSynthError("unknown pattern action '%s' (get|set|clear|load|export)" % action,
                             "BAD_ARGUMENT")


def tool_modules(args):
    opts = dict(args)
    target = opts.pop("instance", None)
    if opts.get("action", "list") != "list":
        if not isinstance(target, str) or parse_instance_spec(target)[0] != "port":
            raise osx.ErraSynthError("Pin instance='port:PORT@ID' before targeting a module", "BAD_ARGUMENT")
        session = _session_client.get()
        if session is not None:
            opts.setdefault("instanceId", session.expected_instance_id)
    return _as_text(get_client(target).modules(**opts))


def tool_performance(args):
    action = args.get("action", "read")
    if action not in ("start", "read", "stop"):
        raise osx.ErraSynthError("Use start, read or stop", "BAD_ARGUMENT")
    target = args.get("instance")
    if action != "read" and (not isinstance(target, str) or parse_instance_spec(target)[0] != "port"):
        raise osx.ErraSynthError("Pass editTarget as instance before starting or stopping measurement", "BAD_ARGUMENT")
    client = get_client(target)
    return _as_text(client.performance(action))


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
        raise _reply_error(reply, "collecting diagnostics failed")
    return _as_text(reply)


def draft_guide(cli):
    guide = {
        "entry": "--draft --file PLAN.json" if cli else "draft_preset",
        "steps": list(draft.STEPS),
        "example": {"steps": [{"tool": "wavetable", "arguments": {"action": "status"}}]},
        "save": "Use saveAs with a new absolute .errasynth path. The filename sets the preset name. Omit instance.",
    }
    if cli:
        guide.update(inspect="--draft --describe TOOL", help="--draft --help", stdin="--draft --stdin")
    return guide


def tool_draft_preset(args: dict) -> str:
    """Reuse sound handlers with a private, pinned client for this batch only."""
    def bad(reason):
        raise osx.ErraSynthError(reason, "BAD_ARGUMENT")

    if isinstance(args, dict) and "presetName" in args:
        bad("Omit presetName. Save with saveAs and the desired filename, e.g. Sage.errasynth.")
    if not isinstance(args, dict) or args.keys() - draft.SCHEMA["properties"].keys():
        bad("Use steps, saveAs, keep, draftId or close. Drafts cannot target an instance.")
    for key in ("keep", "close"):
        if type(args.get(key, False)) is not bool:
            bad(key + " must be boolean")
    if "draftId" in args and (not isinstance(args["draftId"], str) or not args["draftId"]):
        bad("Expected a retained draftId")
    if args.get("close") and set(args) != {"draftId", "close"}:
        bad("Discard with draftId and close=true only")
    if "saveAs" in args:
        dest = args["saveAs"]
        if (not isinstance(dest, str) or not Path(dest).is_absolute()
                or Path(dest).suffix.lower() != ".errasynth" or not Path(dest).parent.is_dir()
                or os.path.lexists(dest)):
            bad("saveAs needs a new absolute .errasynth path in an existing directory")
    steps = args.get("steps", [])
    if not isinstance(steps, list) or len(steps) > 32:
        bad("Expected up to 32 steps")
    if not steps and not (args.get("close") or args.get("saveAs") or args.get("keep")):
        bad("Provide steps, keep=true, saveAs or close=true with draftId")
    plan = []
    for step in steps:
        if (not isinstance(step, dict) or step.keys() - {"tool", "arguments"}
                or step.get("tool") not in draft.STEPS or not isinstance(step.get("arguments", {}), dict)):
            bad("Use {tool, arguments} with a supported draft tool")
        name, payload = step["tool"], dict(step.get("arguments", {}))
        tool = TOOLS_BY_NAME[name]
        schema = tool["inputSchema"]
        if "instance" in payload or payload.keys() - schema["properties"].keys():
            bad("Unexpected field or live target in " + name)
        for key in schema.get("required", []):
            _require(payload, key)
        _check_edit_fields(name, payload)
        if name == "set_parameters" and payload.setdefault("strict", True) is not True:
            bad("Draft parameter batches are strict")
        if name == "set_parameters" and ("presetEdit" in payload or "audition" in payload):
            bad("Omit presetEdit and audition on an isolated draft")
        if name == "wavetable" and (payload.get("action", "status") not in ("generate", "status")
                                    or "wavDir" in payload or "path" in payload):
            bad("Draft wavetable supports status and generate. Use wave_frame for edits.")
        if name == "analyze_preset":
            if "offerPatch" in payload:
                bad("Drafts have no editor for review. Omit offerPatch.")
            if "path" in payload or "wavDir" in payload or payload.get("isolated", True) is not True:
                bad("Analyze the isolated draft only. Omit path and wavDir.")
            if "phrase" not in payload:
                payload["isolated"] = True
        plan.append((tool, payload))

    def execute(client):
        spec = "port:%d" % client.port
        scope = _session_client.set(client)
        target = _instance_spec.set(spec)
        try:
            results = []
            for index, (tool, payload) in enumerate(plan, 1):
                if draft.slot.closing.is_set():
                    raise osx.ErraSynthError("Bridge disconnected", "DRAFT_EXPIRED")
                try:
                    result = tool["handler"](dict(payload, instance=spec))
                    results.append(json.loads(result))
                except osx.ErraSynthError as error:
                    raise osx.ErraSynthError(
                        f"Step {index} ({tool['name']}) failed. Draft discarded. {error}", error.code) from error
            reply = {"mode": "offlineDraft", "results": results}
            if "saveAs" in args:
                if draft.slot.closing.is_set():
                    raise osx.ErraSynthError("Bridge disconnected", "DRAFT_EXPIRED")
                if not client.hello().get("capabilities", {}).get("namedSnapshot"):
                    raise osx.ErraSynthError("Use the draft worker packaged with this Bridge", "DRAFT_UNAVAILABLE")
                reply["saved"] = client.call(cmd="saveSnapshot", path=args["saveAs"], nameFromFile=True)
            return reply
        finally:
            _instance_spec.reset(target)
            _session_client.reset(scope)

    try:
        return _as_text(draft.slot.run(args, execute))
    except OSError as error:
        raise osx.ErraSynthError("Draft I/O failed. " + str(error), "DRAFT_IO") from error
    except (ValueError, TypeError, KeyError) as error:
        bad(str(error))


def run_draft(argv):
    try:
        if argv in (["--help"], ["-h"]):
            print(json.dumps(dict(draft_guide(True), available=bool(draft.worker_path()),
                mode="One fresh instrument per command. Pass up to 32 steps in order. Never target a live instance.",
                limits="Strict parameter writes. Wavetable status or generate. Isolated analysis without file paths.",
                example={"steps": [{"tool": "wavetable", "arguments": {"action": "generate", "oscillator": 1,
                    "harmonics": [1, .1], "endHarmonics": [1, .4], "frames": 8}},
                    {"tool": "connect_modulation", "arguments": {"source": "lfo_1",
                     "destination": "osc_1_wave_frame", "amount": .4}},
                    {"tool": "list_modulation_connections"}]}), ensure_ascii=False))
            return 0
        if len(argv) == 2 and argv[0] == "--describe" and argv[1] in draft.STEPS:
            schema = TOOLS_BY_NAME[argv[1]]["inputSchema"]
            properties = dict(schema["properties"])
            properties.pop("instance", None)
            if argv[1] == "wavetable":
                properties = {k: v for k, v in properties.items() if k in (
                    "action", "oscillator", "harmonics", "endHarmonics", "frames", "name")}
                properties["action"] = {"type": "string", "enum": ["generate", "status"]}
            if argv[1] == "analyze_preset":
                for key in ("path", "wavDir", "isolated"):
                    properties.pop(key, None)
            if argv[1] == "set_parameters":
                properties.pop("strict", None)
                properties.pop("presetEdit", None)
                properties.pop("audition", None)
            print(json.dumps(dict(schema, properties=properties), ensure_ascii=False))
            return 0
        if argv == ["--stdin"]:
            payload = json.loads(sys.stdin.read().lstrip("\ufeff"))
        elif len(argv) == 2 and argv[0] == "--file":
            payload = json.loads(Path(argv[1]).read_text(encoding="utf-8-sig"))
        else:
            raise ValueError("Use --draft --help for steps or --draft --describe TOOL. Run --draft --stdin or --draft --file PLAN.json")
        if not isinstance(payload, dict) or payload.keys() & {"draftId", "keep", "close"}:
            raise ValueError("One-shot draft expects {steps, saveAs?}. Retained drafts require MCP.")
        print(tool_draft_preset(payload))
        return 0
    except (ValueError, OSError, osx.ErraSynthError) as error:
        failure = error if isinstance(error, osx.ErraSynthError) else osx.ErraSynthError(str(error), "BAD_ARGUMENT")
        print(json.dumps(failure.as_dict(), ensure_ascii=False))
        return 2



def tool_save_preset(args: dict) -> str:
    """Persist the live patch so the agent's work survives the session."""
    path = _require(args, "path")
    reply = get_client().save_preset(
        path,
        overwrite=bool(args.get("overwrite", False)),
        note=args.get("note"), style=args.get("style"), author=args.get("author"),
        snapshot=bool(args.get("snapshot", False)))
    if not reply.get("ok"):
        raise _reply_error(reply, "save failed")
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
               reply.get("httpStatus")),
            # A refusal from the service is not something to retry blindly: a
            # 429 or a 401 will answer the same way. Anything else is unknown.
            "SERVICE_REFUSED" if reply.get("httpStatus") else "COMMAND_FAILED")
    return _as_text(reply)


def tool_undo(args: dict) -> str:
    return _as_text(get_client().undo(args.get("action") or "undo"))


def _frame_window(samples, elapsed_ms):
    """Summarize observations only. Do not infer a full modulation cycle or sound."""
    result = {"samples": len(samples), "elapsedMs": elapsed_ms,
              "scope": "Sampled central positions only. Gaps, fast motion and per-voice spread may be missed."}
    for key in ("raw", "driven"):
        values = [sample[key] for sample in samples]
        result[key + "Range"] = [min(values), max(values)]
    frames = [sample["sourceFrame"] for sample in samples if sample.get("sourceFrame")]
    result["frameSamples"] = len(frames)
    if len(frames) != len(samples):
        result["incomplete"] = samples[-1].get("sourceFrameUnavailable", "missingSourceFrame")
    elif len({(f["frames"], f["mode"]) for f in frames}) != 1:
        result["incomplete"] = "frameCountOrModeChanged"
    else:
        positions = [f["position"] for f in frames]
        result["positionRange"] = [min(positions), max(positions)]
        result["heldTailSamples"] = sum(f["heldTail"] for f in frames)
    return result


def tool_readout(args: dict) -> str:
    name = _require(args, "name")
    if "windowMs" not in args:
        return _as_text(get_client().readout(name))
    window = args["windowMs"]
    if (type(window) is not int or not 100 <= window <= 3000 or
            name not in ("osc_1_wave_frame", "osc_2_wave_frame", "osc_3_wave_frame")):
        raise osx.ErraSynthError("windowMs requires 100..3000 integer ms and osc_1..3_wave_frame", "BAD_ARGUMENT")
    client = get_client()
    if not client.expected_instance_id:
        # Do not mutate a client shared with other requests or follow port reuse.
        identity = client.hello().get("instanceId")
        if not identity:
            raise osx.ErraSynthError("Use a single readout on older plugins without instanceId", "UNSUPPORTED")
        client = osx.Client(client.port)
        client.expected_instance_id = identity
    start = time.monotonic()
    deadline = start + window / 1000
    samples = []
    while True:
        sample = client.readout(name)
        samples.append(sample)
        remaining = deadline - time.monotonic()
        if not sample.get("sourceFrame") or remaining <= 0:
            break
        time.sleep(0.05)
    sample["frameWindow"] = _frame_window(samples, round((time.monotonic() - start) * 1000))
    return _as_text(sample)


#: Inline PNGs above this stay on disk. Base64 costs a third more bytes and all
#: of it lands in the model's context, so past this the path is more useful.
MAX_INLINE_IMAGE_BYTES = 2 * 1024 * 1024


def tool_page(args: dict):
    """Bring a page forward, optionally photographing it.

    `as` decides how a snapshot comes back: "image" (the default when a
    snapshot was asked for) returns the PNG as an image block the model can
    actually look at; "path" returns just the file name, for a caller that
    wants to hand it somewhere else.
    """
    name = _require(args, "name")
    reading = get_client().page(name, args.get("snapshot"), args.get("file"))
    written = reading.get("snapshot")

    how = args.get("as") or ("image" if written else "path")
    if not written or how == "path":
        return _as_text(reading)

    try:
        size = os.path.getsize(written)
        if size > MAX_INLINE_IMAGE_BYTES:
            return _as_text(dict(reading, inline=False,
                                 why="%d bytes is over the %d-byte inline limit"
                                     % (size, MAX_INLINE_IMAGE_BYTES)))
        with open(written, "rb") as fh:
            data = base64.b64encode(fh.read()).decode("ascii")
    except OSError as e:
        return _as_text(dict(reading, inline=False, why="cannot read the png: %s" % e))

    summary = dict(reading)
    summary["inline"] = True
    summary["bytes"] = size
    return RichContent([
        {"type": "text", "text": _as_text(summary)},
        {"type": "image", "data": data, "mimeType": "image/png"},
    ])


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


def tool_listen(args: dict) -> str:
    """HEARING-CAPABLE MODELS ONLY: record live output to a wav and return its path."""
    if not hearing_enabled():
        raise osx.ErraSynthError(
            "listen is only exposed for hearing-capable models (set ERRASYNTH_HEARING=1). "
            "If you cannot hear audio, use analyze_preset instead.", "LISTEN_DISABLED")
    client = _instrument_client()
    wav = _require(args, "wav")
    seconds = min(max(float(args.get("seconds", 2.0)), 1.0), 30.0)
    hz = min(max(float(args.get("hz", 20.0)), 1.0), 60.0)
    channels = 1 if int(args.get("channels", 2)) == 1 else 2
    return _as_text(client.listen_to_wav(wav, seconds=seconds, channels=channels, hz=hz))


def _check_edit_fields(name, args):
    """Reject ambiguous edit targets before either frontend dispatches them."""
    if "dry_run" in args or (name != "set_parameters" and {"dryRun", "presetEdit", "audition"}.intersection(args)):
        raise osx.ErraSynthError("Use set_parameters with dryRun=true to preview.", "BAD_ARGUMENT")
    if ("previewId" in args or "allowStoppedAudio" in args) and name != "apply_parameter_preview":
        raise osx.ErraSynthError("Use previewId and allowStoppedAudio only with apply_parameter_preview.", "BAD_ARGUMENT")
    if "checkId" in args and name != "get_parameter":
        raise osx.ErraSynthError("Use checkId only with get_parameter. No controls written.", "BAD_ARGUMENT")
    if name == "save_preset" and "name" in args:
        raise osx.ErraSynthError("Use path with the preset filename. Omit name.", "BAD_ARGUMENT")
    if name == "set_modulation" and "index" in args:
        raise osx.ErraSynthError(
            "Use source and destination from list_modulation_connections. Omit index.", "BAD_ARGUMENT")


def _require(args: dict, key: str):
    if key not in args or args[key] is None:
        raise osx.ErraSynthError("missing required argument '%s'" % key, "BAD_ARGUMENT")
    return args[key]


def _reply_error(reply: dict, fallback: str) -> osx.ErraSynthError:
    """The failure a reply describes, carrying the plugin's code when it sent one.

    Commands that report failure in the body (import, save, analyze, generate)
    reach here rather than through `Client.call`, which is why they need this
    instead of the automatic path.
    """
    message = reply.get("error") or reply.get("message") or fallback
    return osx.ErraSynthError(message, reply.get("code") or osx.classify(message))


PARAM_NAME = {
    "type": "string",
    "description": "Control name, e.g. 'filter_1_cutoff'. The human label works too "
                   "('Filter 1 Cutoff'). Enum controls also accept their labels.",
}

TRIAL_ROUTE = {
    "type": "object", "additionalProperties": False,
    "required": ["slot", "source", "destination", "fromAmount", "amount"],
    "properties": {"slot": {"type": "integer", "minimum": 1},
                   "source": {"type": "string"}, "destination": {"type": "string"},
                   "fromAmount": {"type": "number", "minimum": -1, "maximum": 1},
                   "amount": {"type": "number", "minimum": -1, "maximum": 1}},
}

TOOLS = [
    {
        "name": "draft_preset",
        "description": "Design a new offline instrument without opening a DAW. Never targets a live instance. "
                       "Use ordered steps [{tool, arguments}] with existing sound tool arguments, no instance. "
                       "Strict edits, wavetable status/generate, wave_frame and isolated analysis without file paths. "
                       "Use keep=true on each call to retain, continue with draftId in this Bridge within 5 minutes. "
                       "Execution errors discard the draft. Save using saveAs, or discard with draftId and close=true.",
        "inputSchema": draft.SCHEMA,
        "handler": tool_draft_preset,
    },
    {
        "name": "list_instances",
        "description": "Start here. Read-only discovery. One instance includes a patch overview and supported workflow. "
                       "For several instances confirm the requested target before calling get_status. Pin instance=target on every call.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "no_current": {"type": "boolean",
                               "description": "skip resolving which one is current (pure discovery)"},
            },
            "additionalProperties": False,
        },
        "handler": tool_list_instances,
    },
    {
        "name": "get_status",
        "description": "Which ErraSynth instance this session drives: pid, port, version, "
                       "read-only patch overview, wavetable workflow, routing, pattern count and audio options.",
        "inputSchema": {"type": "object", "properties": {
            "preflight": {"type": "boolean", "default": False,
                          "description": "Read defaults, sample use and backup scope before replacing a patch. Never resets."},
            "design": {"type": "boolean", "default": False,
                       "description": "Include preflight, frame scan limits, oscillator destinations, filter switches, full routes, shared sources and FX route warnings."}
        }, "additionalProperties": False},
        "handler": tool_get_status,
    },
    {
        "name": "list_parameters",
        "description": "Use wavetable for source replacement. Every parameter comes with min/max, units and - for "
                       "enum controls - the list of allowed labels, so you can pick meaningful "
                       "values instead of guessing numbers. Use 'prefix' to narrow (e.g. 'filter_1', "
                       "'osc_2', 'env_3', 'lfo_1', 'reverb', 'delay').",
        "inputSchema": {
            "type": "object",
            "properties": {
                "prefixes": {"type": "array", "items": {"type": "string", "minLength": 1},
                             "minItems": 1, "maxItems": osx.BRIDGE_PREFIX_LIMIT, "description": "Read multiple groups together instead of prefix."},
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
                       "'names'. To verify an applied preview, pass only checkId on its original instance after host audio runs. A match is a snapshot.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": PARAM_NAME,
                "names": {"type": "array", "items": {"type": "string"},
                          "description": "read several at once"},
                "checkId": {"type": "string", "pattern": "^[0-9a-f]{32}$",
                            "description": "Read-only check from apply_parameter_preview. Omit name and names."},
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
        "description": "Prefer strict=true. Legacy raw batches can partially write. dryRun=true previews only. "
                       "With physicalUnits, strict unit objects work alongside raw values: env_1_attack {ms:3} or {s:0.003}, "
                       "lfo_1_frequency {hz:2} with lfo_1_sync=0, filter_1_cutoff {hz:900}, volume {db:-6}. "
                       "Writes return a raw name/value map without an ok field.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "dryRun": {"type": "boolean", "default": False,
                           "description": "Requires parameterPreview. Strict read-only check. Review valid, errors and changes."},
                "audition": {
                    "type": "object", "additionalProperties": False, "required": ["source"],
                    "description": "Add only to a dryRun=true presetEdit=true preview for isolated A/B of 1..8 changed continuous knobs. One pass of the instrument PROJECT or preset DEMO. No DAW timeline, track FX or user rack. wavDir explicitly requests local WAVs.",
                    "properties": {
                        "source": {"type": "string", "enum": ["project", "demo"]},
                        "tailSeconds": {"type": "number", "minimum": 0, "maximum": 15, "default": 1},
                        "wavDir": {"type": "string", "description": "Existing folder for A/B WAVs and matched pair when measurable."}}},
                "presetEdit": {"type": "boolean", "default": False,
                               "description": "Requires presetEdit. Strict instrument edit without automation points. Add dryRun=true for a previewId if applyParameterPreview is available. For pending host edits process audio, then read back. Host displays may lag."},
                "strict": {"type": "boolean", "default": False,
                           "description": "0.4.8+: validate every control and range before any write, then group undo. Use JSON numbers, booleans or known labels. Older plugins reject this command."},
                "values": {"type": "object", "description": "object of control name -> value"},
            },
            "required": ["values"],
            "additionalProperties": False,
        },
        "handler": tool_set_parameters,
    },
    {
        "name": "apply_parameter_preview",
        "description": "Apply a reviewed preview once on the same instrument. PREVIEW_NEEDS_AUDIO writes nothing. Ask to resume processing. Never bypass or retry automatically. If stale, keep user edits. Use readback after audio runs and before saving.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "previewId": {"type": "string", "pattern": "^[0-9a-f]{32}$", "description": "Single-use ID. Last 8 previews per instance, 5 minutes."},
                "allowStoppedAudio": {"type": "boolean", "default": False, "description": "Only with previewAudioGuard and explicit permission to edit with audio processing stopped. Later host input can change the result."},
            },
            "required": ["previewId"],
            "additionalProperties": False,
        },
        "handler": tool_apply_parameter_preview,
    },
    {
        "name": "reset_parameters",
        "description": "Restore parameter defaults only. Does not verify clean tables, routes, samples or pattern. All parameters, or one parameter ('name'), or a "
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
        "description": "Wire a source to a destination when the parameter needs to move. "
                       "Check existing routes first.",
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
        "description": "Load a native .errasynth preset, Serum 1 (.fxp), Serum 2 (.SerumPreset) or Vital "
                       "(.vital). Open FX-only presets in ErraSynth FX. FX imports only compatible "
                       "instrument settings. Check notes and dropped, then save to a separate file.",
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
        "name": "modules",
        "description": "List installed Faust effects and live user rack. With permission load a trusted key, set one native value, move or remove by moduleId. Pin port and instanceId except list (automatic in --session). With moduleMeasure, measure a moduleId offline at base values. No microphone or playback. Re-list after undo or reload. Rack edits do not prove audible change.",
        "inputSchema": {"type": "object", "properties": {
            "action": {"type": "string", "enum": ["list", "load", "set", "move", "remove", "measure"], "default": "list"},
            "instanceId": {"type": "string", "description": "Copy from list for targeted MCP operations"},
            "key": {"type": "string", "description": "load: exact available key, never a path"},
            "moduleId": {"type": "integer", "minimum": 0, "description": "set/move/remove/measure: live ID, not slot"},
            "input": {"type": "string", "enum": ["tone", "noise", "note"], "description": "measure: 2s stepped 250 Hz tone (default), noise, or isolated instrument note"},
            "note": {"type": "integer", "minimum": 0, "maximum": 127, "description": "note input only, default 60"},
            "velocityMidi": {"type": "integer", "minimum": 1, "maximum": 127, "description": "note input only, default 102"},
            "wavDir": {"type": "string", "description": "measure: optional existing absolute output directory. Omit for metrics only."},
            "address": {"type": "string", "description": "set: exact address from parameters"},
            "value": {"type": "number", "description": "set: native units within min and max"},
            "position": {"type": "integer", "minimum": 1, "maximum": 8, "description": "move: one-based"}
        }, "additionalProperties": False},
        "handler": tool_modules,
    },
    {
        "name": "performance",
        "description": "On demand processBlock wall time as % of each block budget. start resets, read samples, stop freezes. Default off. Pin instance for start/stop. Not system CPU or audible dropouts. Percentiles use up to 2048 recent blocks.",
        "inputSchema": {"type": "object", "properties": {
            "action": {"type": "string", "enum": ["start", "read", "stop"], "default": "read"}
        }, "additionalProperties": False},
        "handler": tool_performance,
    },
    {
        "name": "analyze_preset",
        "description": "Use phrase for notes, chords, tails and level-matched A/B via wavDir. Check phraseRender first. "
                       "For single notes render the patch offline and read back what it actually sounds like: "
                       "rmsDb / peakDb / crest, zcr, attackMs, centroidHz / bandwidthHz, bandsDb "
                       "(8 log bands from 40 Hz up), and midRms / sideToMidDb / correlation for "
                       "stereo, plus 'fingerprint'. Offline measurements cannot identify a table "
                       "or prove what is playing live. Use wavetable status for identity; "
                       "listen, if listed, captures live output. For interpretation, "
                       "higher centroidHz is brighter, longer attackMs is slower, "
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
                "phrase": {"type": "object", "additionalProperties": False,
                           "oneOf": [{"required": ["notes"]}, {"required": ["source"]}],
                           "description": "Continuous isolated playback with built-in FX, no user rack. 0.05..30s including tail. Use explicit notes or with rollPhrase use source project or demo plus optional tailSeconds only. PROJECT is internal to ErraSynth. Supports wavDir and one trial.",
                           "properties": {
                               "source": {"type": "string", "enum": ["project", "demo"]},
                               "units": {"type": "string", "enum": ["seconds", "beats"], "default": "seconds"},
                               "bpm": {"type": "number", "minimum": 20, "maximum": 300},
                               "tailSeconds": {"type": "number", "minimum": 0, "maximum": 15, "default": 1},
                               "notes": {"type": "array", "minItems": 1, "maxItems": 128,
                                         "items": {"type": "object", "additionalProperties": False,
                                                   "required": ["note", "velocity", "start", "length"],
                                                   "properties": {"note": {"type": "integer", "minimum": 0, "maximum": 127},
                                                                  "velocity": {"type": "integer", "minimum": 1, "maximum": 127},
                                                                  "start": {"type": "number", "minimum": 0},
                                                                  "length": {"type": "number", "exclusiveMinimum": 0}}}}}},
                "routeTrial": dict(TRIAL_ROUTE, description="With phrase only. Compare current A vs one existing depth B. Read original slot and amount first. No live edits."),
                "offerPatch": {"type": "boolean", "description": "Requires offerPatch capability plus phrase and patchTrial. Offer matched A/B to the user on the AI page for 5 minutes. Wait for the user. No live writes."},
                "patchTrial": {
                    "type": "object", "additionalProperties": False, "minProperties": 1,
                    "description": "Requires patchTrial and phrase. Compare current A vs one combination B. "
                        "Use exact raw original and proposed values for continuous oscillator, filter, envelope, LFO, macro or built-in FX controls. "
                        "Routes must exist and be active. No live writes or reference options. wavDir gives referenceWav, wav and matched pair when measurable.",
                    "properties": {
                        "parameters": {"type": "array", "minItems": 1, "maxItems": 8, "items": {
                            "type": "object", "additionalProperties": False,
                            "required": ["name", "from", "value"],
                            "properties": {"name": {"type": "string"}, "from": {"type": "number"},
                                           "value": {"type": "number"}}}},
                        "routes": {"type": "array", "minItems": 1, "maxItems": 4, "items": TRIAL_ROUTE}}},
                "keepReference": {"type": "boolean", "description": "Phrase only. Keep A in this instance, replacing its previous reference. Returns referenceId."},
                "comparePhrase": {"type": "string", "description": "Repeat the same phrase with A's referenceId. Returns raw loudness delta and matchedA/B files with wavDir. Silent or <400 ms clips may return matchUnavailable."},
                "grid": {"type": "object", "additionalProperties": False,
                         "description": "With noteGrid use {} for 5 pitches x 3 MIDI velocities from one isolated snapshot. Optional seconds 0.05..5. Ascending axes. No path, repeats or comparison.",
                         "properties": {
                             "notes": {"type": "array", "minItems": 1, "maxItems": 5, "uniqueItems": True,
                                       "items": {"type": "integer", "minimum": 0, "maximum": 127}},
                             "velocitiesMidi": {"type": "array", "minItems": 1, "maxItems": 3, "uniqueItems": True,
                                                "items": {"type": "integer", "minimum": 1, "maximum": 127}}}},
                "raw": {"type": "boolean", "description": "Grid only. Include all measurement fields."},
                "wavDir": {"type": "string", "description": "Grid or phrase. Existing absolute directory for float WAVs."},
                "trackChanges": {"type": "boolean", "description": "Optional on an isolated repeats=3 or 5 baseline. Keep the report intact. compareTo then includes base control, rendered wavetable, modulation slot and supported LFO curve changes. Null lfoShapes means unavailable."},
                "directions": {"type": "object", "description": "Optional with compareTo only. Check explicit numerical trends, not perceived quality.",
                               "properties": {k: {"type": "string", "enum": ["higher", "lower"]} for k in AB_FLOORS},
                               "additionalProperties": False},
                "compareTo": {"type": "object", "description": "Pass a previous isolated repeats=3 or 5 report from this instance. Reuses its settings, measures current patch and compares each metric. No path."},
                "isolated": {"type": "boolean", "description": "With isolatedAnalysis capability use true to measure the loaded synth in a separate engine. No path, no user rack. Snapshot briefly locks audio. Default false suspends the instance."},
                "repeats": {"type": "integer", "enum": [1, 3, 5],
                            "description": "Default 1 returns the original reading. 3 or 5 discard a warmup and return median/min/max per metric, up to 5s each."},
                "seconds": {"type": "number", "description": "render length 0.05-30, default 2"},
                "note": {"type": "integer", "description": "MIDI note to render, default 60"},
                "velocity": {"type": "number", "description": "0-1, default 0.8"},
            },
            "additionalProperties": False,
        },
        "handler": tool_analyze_preset,
    },
    {
        "name": "export_result",
        "description": "Offline single-note WAV. Suspends audio during render. Choose fresh paths and specify preset ending in .errasynth. Render once and write the three files that make the result portable: "
                       "the audio, the preset that produced it, and a sidecar naming both. Use "
                       "this instead of analyze_preset + save_preset when the pair is going to "
                       "be delivered: two separate calls are two chances to disagree, and then "
                       "the pair that was measured is not the pair that was saved. Existing "
                       "files are refused before the (expensive) render unless overwrite is "
                       "true. The reply is the analysis, plus `export` naming the three paths; "
                       "`ok:false` means the wav landed but the preset half did not.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "wav": {"type": "string",
                        "description": "where to render the audio; the other two default to "
                                       "this name with .vital and .match.json"},
                "preset": {"type": "string", "description": "Use a fresh .errasynth path for native output. Default: <wav stem>.vital"},
                "json_path": {"type": "string",
                              "description": "default: <wav stem>.match.json"},
                "overwrite": {"type": "boolean", "description": "replace existing files"},
                "seconds": {"type": "number", "description": "render length 0.05-30, default 2"},
                "note": {"type": "integer", "description": "MIDI note to render, default 60"},
                "velocity": {"type": "number", "description": "0-1, default 0.8"},
                "genome": {"type": "object",
                           "description": "optional search provenance; it travels in the "
                                          "sidecar because a preset cannot carry it"},
            },
            "required": ["wav"],
            "additionalProperties": False,
        },
        "handler": tool_export,
    },
    {
        "name": "wave_frame",
        "description": "Edit a Wave Source before modifiers. Pin instance='port:PORT@ID'. get at timeline "
                       "position 0..256 (0..255 without waveFrameEndpoint) lists keyframe positions, revision and sine spectrum. "
                       "preview or set partials=[{bin:2,amplitude:0.3,phaseDeg:90}] (omitted fields "
                       "preserved), or replace 2048 samples. Use insert=true only between/outside keys. "
                       "morph changes interpolation for the whole group. Preview describes source edits "
                       "with current positions, not audio. set requires revision from get or preview. "
                       "get/set may return renderedFrames for the whole oscillator. Read back nearby positions.",
        "inputSchema": {"type": "object", "additionalProperties": False,
                        "required": ["oscillator", "position"], "properties": {
            "oscillator": {"type": "integer", "minimum": 1, "maximum": 3},
            "position": {"type": "integer", "minimum": 0, "maximum": 256},
            "group": {"type": "integer", "minimum": 1, "maximum": 256, "default": 1},
            "op": {"type": "string", "enum": ["get", "preview", "set"]},
            "revision": {"type": "string"},
            "recipe": {"type": "object", "additionalProperties": False, "required": ["endPosition", "steps"],
                       "description": "With waveRecipe: preview/set existing keys from position through endPosition (up to 64). Require revision. Do not combine with other edits. Scale bins 2..1023, preserve fundamental. Optional endGain varies by timeline position. sortBrightness orders by ascending power centroid.",
                       "properties": {"endPosition": {"type": "integer", "minimum": 0, "maximum": 256},
                                      "steps": {"type": "array", "minItems": 1, "maxItems": 8,
                                                "items": {"type": "object", "required": ["op"], "additionalProperties": False,
                                                          "properties": {"op": {"type": "string", "enum": ["reverse", "sortBrightness", "scale"]},
                                                                         "band": {"type": "string", "enum": ["odd", "even", "all"]},
                                                                         "gain": {"type": "number", "minimum": 0, "maximum": 2, "description": "Required for scale only"},
                                                                         "endGain": {"type": "number", "minimum": 0, "maximum": 2},
                                                                         "firstBin": {"type": "integer", "minimum": 2, "maximum": 1023},
                                                                         "lastBin": {"type": "integer", "minimum": 2, "maximum": 1023}}}}}},
            "insert": {"type": "boolean"},
            "morph": {"type": "string", "enum": ["hold", "time", "spectral"],
                      "description": "hold, linear time-domain or linear spectral interpolation"},
            "firstBin": {"type": "integer", "minimum": 1, "maximum": 1023},
            "bins": {"type": "integer", "minimum": 1, "maximum": 128, "default": 12},
            "includeSamples": {"type": "boolean", "default": False},
            "samples": {"type": "array", "minItems": 2048, "maxItems": 2048,
                        "items": {"type": "number", "minimum": -1, "maximum": 1}},
            "partials": {"type": "array", "minItems": 1, "maxItems": 128,
                         "items": {"type": "object", "additionalProperties": False,
                                   "required": ["bin"], "properties": {
                "bin": {"type": "integer", "minimum": 1, "maximum": 1023},
                "amplitude": {"type": "number", "minimum": 0, "maximum": 2},
                "phaseDeg": {"type": "number", "minimum": -180, "maximum": 180}}}},
        }},
        "handler": tool_wave_frame,
    },
    {
        "name": "lfo_shape",
        "description": "LFO curve, separate from connect_modulation. get reads, preview evaluates "
                       "33 levels without writing, set replaces the curve (pass editTarget as instance). "
                       "Use 2..100 points [phase,level,optional outgoing power]. Phase strictly "
                       "increases from 0 to 1, level 0 low to 1 high, power -20..20. Example "
                       "[[0,0],[0.2,1],[1,0]]. Requires lfoShape capability.",
        "inputSchema": {"type": "object", "additionalProperties": False, "required": ["lfo"],
                        "properties": {
            "lfo": {"type": "integer", "minimum": 1, "maximum": 8},
            "op": {"type": "string", "enum": ["get", "preview", "set"]},
            "action": {"type": "string", "enum": ["get"], "description": "Read-only compatibility alias. Omit when using op."},
            "points": {"type": "array", "minItems": 2, "maxItems": 100,
                       "items": {"type": "array", "minItems": 2, "maxItems": 3,
                                 "items": {"type": "number"}}},
            "smooth": {"type": "boolean"},
        }},
        "handler": tool_lfo_shape,
    },
    {
        "name": "wavetable",
        "description": "OSC 1-3 source material. status reads name, rendered frames and renderId "
                       "when available. search by query (8 matches by default); page using nextOffset. "
                       "With waveAudition, audition compares original (0) and 1..3 candidates without edits. "
                       "apply uses the latest auditionId and candidate index once. "
                       "rank=bright/dark/moving measures up to 5 source frames. generate replaces "
                       "a slot with additive sine partials [fundamental, second, ...]; add "
                       "endHarmonics to morph. Check capabilities waveRank and harmonics. "
                       "load replaces ONE oscillator using a returned relative path; read renderChanged "
                       "(null = unknown). save writes .errawt; use rel to reload. Writes require "
                       "instance='port:PORT@ID' and oscillator 1..3. For motion inside a multi-frame "
                       "table modulate osc_1_wave_frame, not the file path.",
        "inputSchema": {"type": "object", "additionalProperties": False, "properties": {
            "action": {"type": "string", "enum": ["status", "search", "load", "save", "generate", "audition", "apply"]},
            "candidates": {"type": "array", "minItems": 1, "maxItems": 3,
                           "items": {"type": "object", "required": ["harmonics"], "additionalProperties": False,
                                     "properties": {
                                         **{k: {"type": "array", "minItems": 1, "maxItems": 128,
                                                "items": {"type": "number", "minimum": -1, "maximum": 1}}
                                            for k in ("harmonics", "endHarmonics")},
                                         "frames": {"type": "integer", "minimum": 1, "maximum": 256,
                                                    "description": "Number of source keyframes."},
                                         "name": {"type": "string", "maxLength": 128}}}},
            "note": {"type": "integer", "minimum": 0, "maximum": 127},
            "velocity": {"type": "number", "minimum": 0, "maximum": 1},
            "seconds": {"type": "number", "minimum": 0.05, "maximum": 5},
            "wavDir": {"type": "string", "description": "Existing absolute directory for optional float WAVs"},
            "auditionId": {"type": "string"},
            "index": {"type": "integer", "minimum": 1, "maximum": 3},
            "rank": {"type": "string", "enum": ["bright", "dark", "moving"]},
            "harmonics": {"type": "array", "minItems": 1, "maxItems": 128,
                          "items": {"type": "number", "minimum": -1, "maximum": 1}},
            "endHarmonics": {"type": "array", "minItems": 1, "maxItems": 128,
                             "items": {"type": "number", "minimum": -1, "maximum": 1}},
            "frames": {"type": "integer", "minimum": 1, "maximum": 256,
                       "description": "Source keyframes: 1 static, 2..256 morph (default 16). Scan 0..renderedFrames-1 or use readback.frames."},
            "oscillator": {"type": "integer", "enum": [1, 2, 3]},
            "library": {"type": "string", "enum": ["errasynth", "serum", "serum2", "vital"]},
            "query": {"type": "string", "description": "case-insensitive substring in relative path"},
            "path": {"type": "string", "description": "search folder or relative file to load"},
            "limit": {"type": "integer", "minimum": 1, "maximum": 300},
            "offset": {"type": "integer", "minimum": 0},
            "name": {"type": "string", "description": "save or generate"},
        }},
        "handler": tool_wavetable,
    },
    {
        "name": "library",
        "description": "The four on-disk libraries - the synth's own ('errasynth'), 'serum', "
                       "'serum2' and 'vital' - and the way to put a wavetable into an oscillator "
                       "from a script. action=list walks folders; wavetables lists every table "
                       "under a folder as a path relative to the library root (capped at 300, "
                       "the synth's own .errawt first) and those are exactly the strings "
                       "wavetable_load takes back; wavetable_load reads .errawt / .vitaltable / "
                       ".wav (2048-sample frames) into slot 0-2; wavetable_save writes a slot out "
                       "as .errawt and returns `rel`, the relative form to load it again (its "
                       "absolute `path` is not loadable); preset_read summarises one foreign "
                       "preset without importing it. Paths are resolved under the library root "
                       "and '..' is refused.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "action": {"type": "string",
                           "enum": ["list", "wavetables", "wavetable_load",
                                    "wavetable_save", "preset_read"],
                           "description": "default: list"},
                "library": {"type": "string",
                            "enum": ["errasynth", "serum", "serum2", "vital"],
                            "description": "default: errasynth"},
                "path": {"type": "string",
                         "description": "folder or file, relative to the library root"},
                "slot": {"type": "integer", "description": "oscillator slot 0-2, default 0"},
                "name": {"type": "string",
                         "description": "wavetable_save: table name (default: the table's own)"},
            },
            "additionalProperties": False,
        },
        "handler": tool_library,
    },
    {
        "name": "sample",
        "description": "Look at one audio file, or cut it into a playable zone kit. action=info "
                       "measures it (level, pitch, length, stereo, the analyser's own notes); "
                       "roots lists every folder the sample strip offers with file counts; "
                       "zones reads the zone table back from the engine - that is the check "
                       "that a slice landed, because slice's own reply only says what it "
                       "built; slice cuts the file into a kit starting at first_key (36 = C1) "
                       "for at most max_keys keys, with sensitivity moving the onset line and "
                       "force standing in for the page's 'cut anyway'; one_per_sound folds "
                       "repeated hits onto one key. selftest runs the analyser's eight cases.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "action": {"type": "string",
                           "enum": ["info", "roots", "zones", "slice", "selftest"],
                           "description": "default: info"},
                "path": {"type": "string",
                         "description": "info and slice: the audio file (absolute)"},
                "first_key": {"type": "integer", "description": "slice: first key, default 36"},
                "max_keys": {"type": "integer", "description": "slice: at most this many keys, "
                                                                "default 64"},
                "sensitivity": {"type": "number", "description": "slice: onset sensitivity, "
                                                                 "default 0.4"},
                "force": {"type": "boolean",
                          "description": "slice: cut even when the guard refuses"},
                "one_per_sound": {"type": "boolean",
                                  "description": "slice: one key per sound (default true)"},
                "sound_merge_db": {"type": "number",
                                   "description": "slice: hits within this of each other count as "
                                                  "one sound, default 4.5"},
            },
            "additionalProperties": False,
        },
        "handler": tool_sample,
    },
    {
        "name": "transcribe",
        "description": "Transcribe an audio file onto the piano roll: audio in, notes out. Slow "
                       "- it decodes the whole file, so it uses its own longer read window "
                       "rather than the ordinary one. clear (default true) replaces the roll "
                       "first; pass false to add. bpm anchors the grid; max_seconds caps how "
                       "much source is decoded; start_seconds moves the read window. The reply "
                       "counts what landed (notes / droppedOver / droppedFull), says how long "
                       "the roll now is, and carries a capped preview of the first notes so you "
                       "can check the decode without a second call to pattern.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "path": {"type": "string", "description": "the audio file to transcribe"},
                "bpm": {"type": "number", "description": "grid tempo; omit to let the decoder decide"},
                "max_seconds": {"type": "number", "description": "cap on source seconds decoded"},
                "start_seconds": {"type": "number", "description": "where the read window starts"},
                "clear": {"type": "boolean",
                          "description": "replace the roll first (default true)"},
                "merge_harmonics": {"type": "boolean",
                                    "description": "decoder override: fold harmonics into one note"},
                "require_onset": {"type": "boolean",
                                  "description": "decoder override: only notes with an onset"},
                "frame_threshold": {"type": "number", "description": "decoder override"},
                "onset_threshold": {"type": "number", "description": "decoder override"},
            },
            "required": ["path"],
            "additionalProperties": False,
        },
        "handler": tool_transcribe,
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
                "duration": {"type": "number",
                             "description": "seconds to hold before releasing; 0 leaves it on. "
                                            "The hold is the client's, not the plugin's - the "
                                            "wire has no duration - so a client that dies "
                                            "mid-hold leaves it down; `all_notes_off` clears it"},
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
                          "description": "for action=set: the whole pattern (up to 2048 notes). "
                                         "Each note is {start, pitch, velocity, length} or "
                                         "[start, pitch, velocity, length], in `units`. "
                                         "Out-of-range values are clamped; notes starting at or "
                                         "past the pattern length are dropped and counted in "
                                         "`droppedOver`; notes beyond the 2048-note capacity are "
                                         "counted in `droppedFull`.",
                          "items": {"type": ["object", "array"]}},
                "length": {"type": "integer",
                           "description": "for action=set: pattern length in `units` "
                                          "(steps 1-1024, or ticks 1-24576; up to 64 bars). "
                                          "Default 64 steps (4 bars); when omitted the pattern "
                                          "grows to fit the last note."},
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
                "snapshot": {"type": "boolean", "description": "Backup without renaming. Fresh .errasynth path only, no metadata or overwrite. Preserve pattern separately."},
                "overwrite": {"type": "boolean", "description": "default false; allow replacing an existing file"},
                "note": {"type": "string", "description": "author note (.fxp has no room for it)"},
                "style": {"type": "string", "enum": PRESET_STYLES, "description": "Use Pad for Ambient Pad. Put details in note."},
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
                "endpoint": {"type": "string", "description": "override the saved endpoint; may only "
                                                            "name a machine on this network (loopback, "
                                                            "private address, local name) - an internet "
                                                            "service has to be configured in SETTINGS"},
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
                       "canRedo, depth and position without moving the cursor. For a presetEdit "
                       "step, changed means the cursor moved. Check preserved for controls left "
                       "at newer values and read back before saving.",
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
                       "For effect_chain_order, effectChain reports configured order, enabled effects and bypass when available. "
                       "For osc_1_wave_frame through osc_3_wave_frame, optional sourceFrame shows "
                       "the central position, mode and heldTail before unison spread. "
                       "Optional windowMs samples a wave_frame during playback. Top-level values are the last read. "
                       "Compare frameWindow.heldTailSamples with frameSamples and check incomplete. "
                       "For sourceFrameUnavailable=messageThreadUnavailable, retry later. "
                       "Voice controls may include unisonVoices or chorusPairs.",
        "inputSchema": {
            "type": "object",
            "properties": {"name": PARAM_NAME,
                           "windowMs": {"type": "integer", "minimum": 100, "maximum": 3000,
                                        "description": "Only osc_1_wave_frame through osc_3_wave_frame. Sample at up to 20 Hz without starting playback."}},
            "required": ["name"],
            "additionalProperties": False,
        },
        "handler": tool_readout,
    },
    {
        "name": "page",
        "description": "Bring an editor tab to the front by name (AI, OSC, SAMPLE, FX, MODULES, "
                       "MATRIX, ROLL, REC, TRANSCRIBE, PRESETS), and optionally look at it. A "
                       "snapshot is returned as an image by default, so you can see the page "
                       "rather than be told its path; pass as='path' to get the file name "
                       "instead. (PrintWindow is black on this window, so the page renders "
                       "itself.) file=<path> hands a file to the page - TRANSCRIBE takes one. "
                       "The SETTINGS overlay is not a tab and cannot be opened here.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "description": "the tab label, e.g. SAMPLE"},
                "snapshot": {"type": "string", "description": "optional .png path to render the page to"},
                "file": {"type": "string", "description": "optional file to hand to the page (TRANSCRIBE)"},
                "as": {"type": "string", "enum": ["image", "path"],
                       "description": "how a snapshot comes back: image (default) or path"},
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
    {
        "name": "listen",
        "requires_hearing": True,
        "description": "HEARING-CAPABLE MODELS ONLY - hard gate. Call this only if you have native audio "
                       "perception (you can actually hear an audio file or PCM stream you receive). If you "
                       "are a text-only model: do NOT call listen, do NOT enable the loop 'just in case', "
                       "and do NOT base decisions on audio you cannot perceive. Hearing numbers is not "
                       "hearing sound - your audio feedback loop is analyze_preset, which is built for "
                       "text-only models and reports rmsDb / centroidHz / bandsDb / sideToMidDb / "
                       "fingerprint. Enabling listen without audio perception lowers accuracy and wastes "
                       "budget. Instrument only. Record FX in the host. Records the synth's LIVE output for seconds (1-30) and writes a standard "
                       "WAV to wav, returning its path and what arrived (sampleRate, channels, frames, "
                       "seconds, dropped, ended, signalDetected, zeroFrameRatio and shortfallFrames). Unlike analyze_preset (offline one-note render) and "
                       "export_result (portable wav+preset), this captures what is actually playing - "
                       "pattern playback, modulation movement, host transport. Loop: change parameters -> "
                       "listen(wav=...) -> hear the wav -> adjust -> repeat. Use short windows (1-3 s) and "
                       "always bound by seconds; never leave a listener running. In a DAW the host "
                       "transport must be rolling; heavy commands (analyze/export/transcribe/generate) "
                       "suspend audio, so a window overlapping one is silent (not a fault). Report what "
                       "you heard - the user decides whether it is good.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "wav": {"type": "string", "description": "where to write the recorded wav (a .wav path "
                                                         "under your home, the temp folder, or the ErraSynth "
                                                         "content tree)"},
                "seconds": {"type": "number", "description": "capture window, 1-30 (default 2)"},
                "hz": {"type": "number", "description": "pushes per second, 1-60 (default 20)"},
                "channels": {"type": "integer", "enum": [1, 2],
                             "description": "1 = mono mix, 2 = stereo (default 2)"},
            },
            "required": ["wav"],
            "additionalProperties": False,
        },
        "handler": tool_listen,
    },
]

TOOLS_BY_NAME = {t["name"]: t for t in TOOLS}


def hearing_enabled() -> bool:
    """Whether the host declared a model that can actually hear audio.

    The plugin cannot see what model sits behind a socket, so the gate for
    `listen` lives on this surface: without ERRASYNTH_HEARING=1 the tool is not
    listed at all and a direct tools/call is refused. Text-only models keep
    analyze_preset as their loop.
    """
    return os.environ.get("ERRASYNTH_HEARING", "").strip() == "1"


# `instance` is added to every schema here, in one place. Written out by hand it
# would be 31 copies of the same paragraph, and the one that gets forgotten is
# the tool the agent needs it on.
INSTANCE_ARG = {
    "type": "string",
    "description": "From list_instances use target for reads, editTarget for writes.",
}
for _tool in TOOLS:
    if _tool["name"] == "draft_preset":
        continue
    _tool["inputSchema"].setdefault("properties", {}).setdefault("instance", INSTANCE_ARG)


# Optional discovery profile for hosts with limited tool context. This changes
# the catalogue, not permissions. The independent hearing gate always applies.
SOUND_TOOLS = (
    "list_instances", "get_status", "wavetable", "wave_frame", "lfo_shape", "list_parameters", "get_parameter", "readout",
    "set_parameters", "apply_parameter_preview", "list_modulation_connections", "connect_modulation", "set_modulation",
    "disconnect_modulation", "play_note", "all_notes_off", "analyze_preset", "export_result", "listen", "performance", "modules",
    "save_preset", "import_preset", "pattern", "undo", "watch",
)


# MCP may serve instruments and FX simultaneously. Only narrow the tool list
# for a pinned Bridge session. Validate instrument actions on the selected client.
INSTRUMENT_TOOLS = frozenset(("wave_frame", "play_note", "all_notes_off", "pattern", "apply_parameter_preview",
                              "analyze_preset", "export_result", "listen"))


def _instrument_client(target=None):
    client = get_client(target)
    if client.hello().get("capabilities", {}).get("oscillators") is False:
        raise osx.ErraSynthError("This is ErraSynth FX. Use host audio or select an instrument port.", "UNSUPPORTED")
    return client


def _session_tool(name, effect):
    tool = TOOLS_BY_NAME[name]
    if not effect:
        return tool
    descriptions = {
        "list_parameters": "Inspect FX parameters and ranges. Try prefixes=[delay_,reverb_].",
        "wavetable": "Read-only library search. FX has no oscillators. Use action=search.",
        "get_status": "Inspect the FX chain, bypass, host target and modulation routes.",
        "get_parameter": "Read one FX parameter by name or several via names.",
        "readout": "Read raw and driven values. For effect_chain_order inspect effectChain.order, enabled and bypassed.",
    }
    schema = tool["inputSchema"]
    props = dict(schema["properties"])
    if name == "set_parameters":
        props.pop("presetEdit", None)
        props.pop("audition", None)
    elif name == "wavetable":
        props = {k: props[k] for k in ("library", "query", "rank", "path", "offset", "limit", "instance")}
        props["action"] = {"type": "string", "enum": ["search"], "default": "search"}
        props["path"] = {"type": "string", "description": "Search folder"}
    elif name == "save_preset":
        props["snapshot"] = dict(props["snapshot"], description="Back up without renaming. Fresh .errasynth path only, no metadata or overwrite.")
    elif name == "connect_modulation":
        props["destination"] = dict(props["destination"], description="FX parameter such as delay_dry_wet")
    elif name == "get_parameter":
        props.pop("checkId", None)
        props["name"] = dict(props["name"], description="FX parameter such as delay_dry_wet")
    elif name == "readout":
        props.pop("windowMs", None)
        props["name"] = {"type": "string", "description": "FX parameter such as effect_chain_order"}
    elif name == "get_status":
        props["design"] = {"type": "boolean", "description": "Include routes, shared modulation sources and FX route warnings."}
        props["preflight"] = {"type": "boolean", "description": "Check FX settings before editing."}
    return dict(tool, description=descriptions.get(name, tool["description"]), inputSchema=dict(schema, properties=props))


def tools_list_payload():
    registry = TOOLS
    if os.environ.get("ERRASYNTH_PROFILE", "").strip().lower() == "sound":
        registry = [TOOLS_BY_NAME[name] for name in SOUND_TOOLS]
    if draft.worker_path() and registry is not TOOLS:
        registry.append(TOOLS_BY_NAME["draft_preset"])
    return [{"name": t["name"], "description": t["description"], "inputSchema": t["inputSchema"]}
            for t in registry
            if t["name"] != "draft_preset" or draft.worker_path()
            if not t.get("requires_hearing") or hearing_enabled()]


# ---------------------------------------------------------------- JSON-RPC
#  Tools run on more than one thread (see main()), and stdout is one pipe: two
#  replies written at once would interleave into a line that is not JSON. The
#  lock is held for the whole line, because a half-written line is worse than a
#  slow one, and a reply is small enough that this is not a throughput question.
_stdout_lock = threading.Lock()


def send(message: dict):
    line = json.dumps(message, ensure_ascii=False) + "\n"
    with _stdout_lock:
        sys.stdout.write(line)
        sys.stdout.flush()


def reply(msg_id, result):
    send({"jsonrpc": "2.0", "id": msg_id, "result": result})


def fail(msg_id, code: int, message: str, data=None):
    error = {"code": code, "message": message}
    if data is not None:
        error["data"] = data
    send({"jsonrpc": "2.0", "id": msg_id, "error": error})


def _inspect_only(name, args):
    # New tools default to protected, including anything that can emit sound,
    # move the editor, create a file or change a patch.
    if name in ("list_instances", "draft_preset", "get_status", "get_parameter",
                "list_parameters", "get_preset_name", "list_modulation_connections",
                "list_modulation_sources", "list_modulation_destinations",
                "list_skin_colours", "readout", "watch"):
        return True
    if name in ("wave_frame", "lfo_shape"):
        return args.get("op", "get") == "get"
    return args.get("action") in {
        "modules": (None, "list"), "performance": (None, "read"),
        "pattern": (None, "get"), "undo": ("info",),
        "wavetable": (None, "status", "search"), "library": ("list", "wavetables"),
    }.get(name, ())


def _select_edit(spec, expected):
    try:
        kind, value = parse_instance_spec(spec)
    except osx.ErraSynthError as error:
        if error.code == "AMBIGUOUS_INSTANCE":
            raise osx.selection_error(error.code, str(error)) from error
        raise
    if kind == "newest":
        for k in ("port", "pid"):
            configured = os.environ.get("ERRA_SYNTH_" + k.upper())
            if configured:
                kind, value = k, int(configured)
                break
    try:
        client = osx.edit_client(port=value if kind == "port" else None,
                                pid=value if kind == "pid" else None, expected=expected)
    except osx.ErraSynthError as error:
        if error.code == "AMBIGUOUS_INSTANCE" and kind == "newest":
            with _clients_lock:
                _edit_ids.setdefault("auto", "")
        raise
    identity = client.expected_instance_id
    key = "port:%d" % client.port
    keys = [key]
    if kind == "pid":
        keys.append("pid:%d" % value)
    if kind == "newest":
        keys.append("auto")
    with _clients_lock:
        changed = not expected and any(_edit_ids.get(k, identity) != identity for k in keys)
        if not changed:
            for k in keys:
                _edit_ids[k] = identity
            _edit_ids["auto"] = identity
    if changed:
        raise osx.selection_error("STALE_INSTANCE", "Target changed. Confirm the new editTarget.")
    return client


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
                "capabilities": {"tools": {"listChanged": False}, "resources": {"listChanged": False, "subscribe": False}},
                "serverInfo": {"name": SERVER_NAME, "version": SERVER_VERSION},
                "instructions": (
                    "Read errasynth://guide/start as needed. For wave_frame read errasynth://guide/frames. "
                    "For sound design see errasynth://guide/design and get_status design=true. "
                    "Keep diagnosis read-only. Respect edit limits before choosing movement for the musical role. "
                    f"Use list_parameters with 1–{osx.BRIDGE_PREFIX_LIMIT} prefixes per call, get_parameter names for readback. "
                    "Start with list_instances. If offlineDraft is offered, use draft_preset for new offline sounds. "
                    "For live targets use patch.workflow when ready. Otherwise use get_status for a confirmed port "
                    "to verify. Use editTarget as instance for edits. Re-select if the ID changes. "
                    "If ambiguous stay read-only. Check pluginKind before editing. For effect use host audio, "
                    "inspect effectChain and follow get_status guide. Instrument-only tools may be listed for other ports. "
                    "For instrument oscillator material use wavetable search then "
                    "load with oscillator 1..3, or generate from harmonics if available. Use wave_frame get, "
                    "preview and set with revision for keyframe and morph edits. Read lfo_shape with op=get. For a multi-frame scan, "
                    "check shared routes and preview lfo_shape before connect_modulation to osc_1_wave_frame. "
                    "Back up preset and pattern separately before editing. watch reports controls; "
                    "analyze_preset measures offline audio; listen, when listed, captures live output."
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
                fail(msg_id, -32602, tool_hint(name, [t["name"] for t in tools_list_payload()]))
                return
            if tool.get("requires_hearing") and not hearing_enabled():
                reply(msg_id, {
                    "content": [{"type": "text",
                                 "text": "[LISTEN_DISABLED] listen is only exposed for "
                                         "hearing-capable models (set ERRASYNTH_HEARING=1). "
                                         "If you cannot hear audio, use analyze_preset."}],
                    "structuredContent": {"ok": False, "code": "LISTEN_DISABLED"},
                    "isError": True,
                })
                return
            # `instance` is read here rather than in all 31 handlers: one place
            # sets it, so a tool added later cannot silently ignore it.
            spec = arguments.get("instance")
            expected = None
            if isinstance(spec, str) and "@" in spec:
                spec, expected = spec.split("@", 1)
                if not spec.startswith("port:") or not expected or "@" in expected:
                    reply(msg_id, {"content": [{"type": "text", "text": "[BAD_ARGUMENT] Invalid editTarget"}], "isError": True})
                    return
                arguments = dict(arguments, instance=spec)
            token = _instance_spec.set(spec)
            scope = _edit_scope.set(None)
            try:
                _check_edit_fields(name, arguments)
                if name == "get_parameter" and "checkId" in arguments and not expected:
                    raise osx.ErraSynthError("Use checkId on the original editTarget.", "BAD_ARGUMENT")
                # Existing rack callers already supply the ID separately.
                if name == "modules" and arguments.get("action", "list") != "list":
                    rack_id = arguments.get("instanceId")
                    if expected and rack_id and expected != rack_id:
                        raise osx.ErraSynthError("Conflicting module target IDs", "BAD_ARGUMENT")
                    expected = expected or rack_id
                if name != "draft_preset" and (expected or not _inspect_only(name, arguments)):
                    _edit_scope.set(_select_edit(spec, expected))
                result = tool["handler"](arguments)
                if isinstance(result, RichContent):
                    reply(msg_id, {"content": list(result), "isError": False})
                else:
                    reply(msg_id, {"content": [{"type": "text", "text": result}],
                                   "isError": False})
            except osx.ErraSynthError as e:
                # A normal, expected failure (bad name, no instance). The code
                # goes in the text because that is the one field every client
                # shows; structuredContent carries it for the ones that parse.
                reply(msg_id, {
                    "content": [{"type": "text", "text": e.as_text()}],
                    "structuredContent": {**e.as_dict(), "message": str(e)},
                    "isError": True,
                })
            except Exception as e:                   # noqa: BLE001
                log("tool %s raised:" % name, traceback.format_exc())
                reply(msg_id, {"content": [{"type": "text",
                                            "text": "[INTERNAL] %s: %s" % (type(e).__name__, e)}],
                               "isError": True})
            finally:
                _edit_scope.reset(scope)
                _instance_spec.reset(token)
            return

        if method == "resources/list":
            reply(msg_id, {"resources": [{"uri": u, "name": GUIDES[u][0], "mimeType": "text/markdown"}
                                         for u in guide_text()]})
            return
        if method == "resources/read":
            uri = params.get("uri")
            content = guide_text().get(uri) if isinstance(uri, str) else None
            if content is None:
                fail(msg_id, -32002, "Unknown ErraSynth guide resource")
            else:
                reply(msg_id, {"contents": [{"uri": uri, "mimeType": "text/markdown", "text": content}]})
            return
        if method in ("resources/templates/list", "prompts/list"):
            if not is_notification:
                reply(msg_id, {"resourceTemplates": []} if method.startswith("resources") else {"prompts": []})
            return

        if is_notification:
            return

        fail(msg_id, -32601, "method not found: %s" % method)

    except Exception as e:                            # noqa: BLE001
        log("handler blew up:", traceback.format_exc())
        if not is_notification:
            fail(msg_id, -32603, "internal error: %s" % e)


#  One slow tool must not freeze the whole session. `generate` waits up to five
#  minutes on an external service and `transcribe` decodes a whole file; run on
#  the stdin thread, either one blocks even `tools/list` - the agent cannot ask
#  what else it could do while the thing it asked for is running, and a client
#  that gives up leaves the server chewing on requests nobody is reading.
#
#  So requests are handed to a small pool and the stdin thread only reads. The
#  pool is hand-rolled rather than ThreadPoolExecutor on purpose: its threads are
#  daemons, so closing stdin ends the process immediately instead of waiting for
#  a five-minute render whose answer nobody is left to receive. JSON-RPC pairs
#  replies to requests by id, so they may arrive out of order.
WORKERS = 8

_jobs: "queue.Queue[dict | None]" = queue.Queue()


def _worker_loop():
    while True:
        message = _jobs.get()
        if message is None:
            return
        try:
            handle(message)
        except BaseException:                     # noqa: BLE001
            # handle() already reports its own failures; this is the belt to its
            # braces, and it must never take the worker down with it.
            log("worker died on a message:", traceback.format_exc())


def monitor_session(client, hello, seconds):
    if not seconds.isdecimal() or not 1 <= int(seconds) <= 3600:
        raise ValueError("Monitor duration must be 1..3600 seconds")
    if not hello.get("capabilities", {}).get("callbackMeter"):
        raise ValueError("No callback meter on this instance")
    epoch = client.call(cmd="performance", action="start", onlyIfIdle=True)["startedEpoch"]
    try:
        until = time.monotonic() + int(seconds)
        print("Block   Avg load   P99 load   Worst ms   Over budget   Voices", file=sys.stderr, flush=True)
        while time.monotonic() < until:
            time.sleep(max(0, min(1, until - time.monotonic())))
            r = client.call(cmd="performance", action="read")
            if r["epoch"] != epoch or not r["enabled"]:
                raise ValueError("Monitor stopped or reset by another client")
            if r["blocks"]:
                print("%5d   %7.2f%%   %7.2f%%   %8.3f   %11d   %s" %
                      (r["blockSize"], r["loadPct"], r["windowLoadPct"]["p99"],
                       r["worstMs"], r["overBudget"], r.get("voices", "-")), file=sys.stderr, flush=True)
            else:
                print("Waiting for audio callbacks...", file=sys.stderr, flush=True)
    finally:
        final = client.call(cmd="performance", action="stop", epoch=epoch)
    if final["epoch"] != epoch:
        raise ValueError("Monitor was reset by another client")
    return final


def run_session(argv):
    """Single invocation from the AI page. No MCP registration or persistent config."""
    verified = False
    try:
        if len(argv) < 2:
            raise osx.selection_error("AMBIGUOUS_INSTANCE", "Run --discover. Verify the intended instance and copy its --session PORT INSTANCE_ID arguments.")
        port, expected, *args = argv
        if not port.isdecimal() or not 1 <= int(port) <= 65535 or not expected:
            raise ValueError("invalid instance address")
        spec = "port:%d" % int(port)
        # Bind all handlers, including the ones that call get_client() without
        # arguments. Never follow the newest instance or a recycled port.
        client = osx.Client(int(port))
        if not args or args in (["--help"], ["-h"]):
            with osx.initial_read_window(FIRST_READ_SECONDS):
                hello = client.hello()
        else:
            hello = client.hello()
        if hello.get("instanceId") != expected:
            raise osx.ErraSynthError("stale instance; copy a new prompt from the intended synth",
                                     "STALE_INSTANCE")
        verified = True
        client.expected_instance_id = expected
        _session_client.set(client)
        _instance_spec.set(spec)
        names = [name for name in SOUND_TOOLS if name not in ("listen", "list_instances")]
        if not hello.get("capabilities", {}).get("moduleRack"):
            names.remove("modules")
        effect = hello.get("capabilities", {}).get("oscillators") is False
        if effect:
            names = [name for name in names if name not in INSTRUMENT_TOOLS]
        if effect and args:
            requested = args[1] if args[0] == "--describe" and len(args) == 2 else args[0]
            if requested in INSTRUMENT_TOOLS:
                raise osx.ErraSynthError("Select an instrument port for " + requested, "UNSUPPORTED")
        if len(args) == 2 and args[0] == "--monitor":
            result = monitor_session(client, hello, args[1])
        elif args in (["--help"], ["-h"]):
            result = {"tools": names, "styles": PRESET_STYLES, "usage": "--guide design for sound design. get_status --stdin with design=true for routing. --monitor SECONDS for live callback budgets. --describe TOOL for schema. TOOL --stdin or TOOL --file PATH for JSON. Offline WAV via export_result (pauses audio). No live capture. Check exit code 0 for success. set_parameters returns a map without ok.",
                      "read": {"list_parameters": {"prefixes": ["osc_1_", "filter_1_"], "names_only": True},
                               "readout": {"name": "osc_1_wave_frame"}},
                      "compare": "analyze_preset isolated=true repeats=3 trackChanges=true. After editing pass that report as compareTo."}
            if effect:
                result = {"tools": names, "usage": "Append --describe TOOL or TOOL --stdin with a JSON object. Use host audio for FX.",
                          "read": {"list_parameters": {"prefixes": ["delay_", "reverb_"], "names_only": True},
                                   "readout": {"name": "effect_chain_order"}},
                          "compare": "Compare the same host loop with and without processing."}
            result.update(connected=True, target=spec, pluginKind=hello.get("pluginKind"))
            if "modules" in names:
                result["read"]["modules"] = {"action": "list"}
            result["examples"] = _read_examples(hello.get("capabilities", {}))
            result["bridgeVersion"] = SERVER_VERSION
            result["version"] = hello.get("version")
            if len(result["examples"]) > 1:
                result["isolatedWav"] = "Add wavDir (existing absolute directory) to audition or grid when shown below. These exclude the user rack."
        elif not args:
            result = {
                "connected": True, "target": spec, "instanceId": expected,
                "bridgeVersion": SERVER_VERSION, "patch": _first_patch(client, hello),
                "version": hello.get("version"), "preset": hello.get("preset"),
                "usage": [
                    "Reuse this exact command prefix including port and ID. The patch is included. Append get_status for full details.",
                    "Append --describe TOOL for JSON arguments, or --guide design|frames|wavetable|feedback|full for instructions.",
                    "Append TOOL --stdin and pipe one UTF-8 JSON object, or append TOOL --file PATH to a UTF-8 JSON file.",
                    ("PowerShell example: '{\"action\":\"status\"}' | & '...ErraSynthBridge.exe' --session PORT ID wavetable --stdin"
                     if NATIVE_WINDOWS else
                     "Example: pipe a JSON object such as '{\"action\":\"status\"}' to the same Python command with wavetable --stdin appended."),
                    "For WAVs from supported audition, phrase or grid calls, add wavDir (existing absolute directory). For a WAV plus preset use export_result (pauses audio).",
                    "Success is exit code 0. Instance is pinned automatically. Keep existing work; make changes only when requested. No live capture.",
                ],
                "tools": names,
                "next": "Check patch.workflow and patch.capabilities. If reads failed, verify with get_status before editing.",
            }
            if effect:
                result["usage"][1:5] = ["Append --help for FX examples. Use readout --stdin with name=effect_chain_order. Wavetable library search is read-only."]
            if result["patch"].get("unavailable"):
                result.update(state="partial", next=PARTIAL_HINT)
        elif len(args) == 2 and args[0] == "--guide":
            content = guide_text().get("errasynth://guide/" + args[1])
            if not content:
                raise ValueError("unknown or missing guide")
            result = {"guide": content}
        elif len(args) == 2 and args[0] == "--describe":
            if args[1] not in names:
                raise ValueError(tool_hint(args[1], names) + " Use --help for the list.")
            tool = _session_tool(args[1], effect)
            result = {k: tool[k] for k in ("name", "description", "inputSchema")}
        else:
            name, *options = args
            if name not in names:
                raise ValueError(tool_hint(name, names) + " Use --help for the list.")
            if options == ["--stdin"]:
                payload = json.loads(sys.stdin.read().lstrip("\ufeff"))
            elif len(options) == 2 and options[0] == "--file":
                payload = json.loads(Path(options[1]).read_text(encoding="utf-8-sig"))
            elif not options and name in ("modules", "performance", "get_status", "list_modulation_connections", "list_parameters", "wavetable"):
                payload = {}
            else:
                raise ValueError("supply TOOL --stdin or TOOL --file PATH with a JSON object")
            if not isinstance(payload, dict) or payload.get("instance", spec) not in (spec, osx.edit_target(client.port, expected)):
                raise ValueError("expected an object for the current instance")
            if "instance" in payload:
                payload["instance"] = spec
            tool = _session_tool(name, effect)
            if effect and name == "wavetable" and payload.setdefault("action", "search") != "search":
                raise osx.ErraSynthError("FX supports wavetable search only", "UNSUPPORTED")
            schema = tool["inputSchema"]
            _check_edit_fields(name, payload)
            unknown = payload.keys() - schema["properties"].keys()
            if unknown and not schema.get("additionalProperties", True):
                raise ValueError("unexpected fields: " + ", ".join(sorted(unknown)))
            payload["instance"] = spec
            for key in schema.get("required", []):
                _require(payload, key)
            result = json.loads(tool["handler"](payload))
        print(json.dumps(result, ensure_ascii=False))
        return 0
    except (ValueError, KeyError, TypeError, OSError, osx.ErraSynthError) as error:
        failure = error if isinstance(error, osx.ErraSynthError) else osx.ErraSynthError(str(error), "BAD_ARGUMENT")
        response = failure.as_dict()
        if failure.code == "TIMEOUT" and getattr(failure, "phase", None) in ("connection", "request", "reply"):
            response["phase"] = failure.phase
        if failure.code == "STALE_INSTANCE":
            response["next"] = "Stop. Copy a fresh prompt from the intended instance. Do not reuse the old ID."
        elif not verified and failure.code in ("TIMEOUT", "UNREACHABLE", "NO_INSTANCE", "UNAUTHORIZED"):
            response["next"] = LOCAL_HINT
            if failure.code == "UNAUTHORIZED":
                # Older plug-ins can include their local registration path.
                response["error"] = "The instance did not accept the local registration."
                if osx.registration_root_mismatch():
                    response["diagnostics"] = {"profilePathMismatch": 1}
                    response["next"] = PROFILE_HINT + response["next"]
            if draft.worker_path():
                response["next"] += (" For a new sound only, with user consent, use --draft --help "
                                     "without session arguments to create a separate preset for import.")
        print(json.dumps(response, ensure_ascii=False))
        return 2


def main() -> int:
    for stream in (sys.stdin, sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")
    if sys.argv[1:2] == ["--draft"]:
        return run_draft(sys.argv[2:])
    if sys.argv[1:] == ["--version"]:
        print(json.dumps({"bridgeVersion": SERVER_VERSION}))
        return 0
    if sys.argv[1:] == ["--discover"]:
        print(json.dumps(_discovery(cli=True)))
        return 0
    if len(sys.argv) == 3 and sys.argv[1] == "--skill" and sys.argv[2] in ("install", "remove", "status"):
        if not NATIVE_WINDOWS:
            print(json.dumps({"ok": False, "error": "Skill registration requires the packaged Windows Bridge."}))
            return 2
        import agent_skill
        return agent_skill.main(sys.argv[2])
    if sys.argv[1:] and sys.argv[1] in ("--skill", "--discover"):
        print("Use --discover" + (" or --skill install|status|remove" if NATIVE_WINDOWS else ""), file=sys.stderr)
        return 2
    if sys.argv[1:] in (["--help"], ["-h"]):
        print(f"ErraSynth Agent Bridge {SERVER_VERSION}. No arguments starts stdio MCP. --version prints Bridge version. "
              "Start with --discover for instances and the single-target patch. "
              + ("Use --skill install|status|remove for Codex. " if NATIVE_WINDOWS else "")
              + ("Use --draft --file PLAN.json for a new offline sound. " if draft.worker_path() else "")
              + "For temporary access open AI > External Agent > Copy Prompt. "
              "Use --session PORT INSTANCE_ID to inspect the target. Append --monitor 30 to time callbacks.")
        return 0
    if sys.argv[1:2] == ["--session"]:
        return run_session(sys.argv[2:])
    if len(sys.argv) == 3 and sys.argv[1] == "--check":
        try:
            port = int(sys.argv[2])
            with osx.Client(port) as client, osx.initial_read_window(FIRST_READ_SECONDS):
                hello = client.hello()
                return 0 if hello.get("ok") and hello.get("pid") and len(guide_text()) == len(GUIDES) else 1
        except Exception:
            return 1
    log("ready; instances in", osx.instance_dir())
    workers = [threading.Thread(target=_worker_loop, name="errasynth-tool-%d" % i,
                                daemon=True)
               for i in range(WORKERS)]
    for w in workers:
        w.start()

    for raw in sys.stdin:
        line = raw.strip()
        if not line:
            continue
        try:
            message = json.loads(line)
        except json.JSONDecodeError as e:
            log("ignoring malformed line:", e)
            continue
        _jobs.put(message)

    log("stdin closed, exiting")
    draft.slot.disconnect()
    # Daemon workers: any render still in flight dies with the process, which is
    # right - the client that asked for it is gone.
    for _ in workers:
        _jobs.put(None)
    return 0


if __name__ == "__main__":
    sys.exit(main())
