"""Stateless, lossless base-control and routing comparisons across Bridge processes."""
import hashlib
import math
import json

from errasynth_client import ErraSynthError


def _canonical(data):
    # JSON clients often round-trip 48000.0 as 48000. Preserve fractional values.
    if isinstance(data, float) and data.is_integer():
        return int(data)
    if isinstance(data, list):
        return [_canonical(x) for x in data]
    if isinstance(data, dict):
        return {k: _canonical(v) for k, v in data.items()}
    return data


def digest(data):
    # Stable across key ordering and whitespace changes. Detect accidental edits,
    # not authenticity. The caller owns the report and must retain its precision.
    try:
        raw = json.dumps(_canonical(data), sort_keys=True, separators=(",", ":"), allow_nan=False)
    except (ValueError, TypeError) as error:
        raise ErraSynthError("Invalid tracking data", "BAD_ARGUMENT") from error
    return hashlib.sha256(raw.encode()).hexdigest()


def report_id(report):
    return digest({k: v for k, v in report.items() if k not in ("reportId", "comparison")})


def capture(client, identity):
    hello = client.hello()
    if not identity or hello.get("instanceId") != identity:
        raise ErraSynthError("Tracking requires a stable instance ID", "NO_INSTANCE")
    if not hello.get("capabilities", {}).get("wavetableStatus"):
        raise ErraSynthError("Tracking requires wavetableStatus", "UNSUPPORTED")
    rows = client.schema()
    if not rows or any("default" not in r or "value" not in r for r in rows):
        raise ErraSynthError("Missing parameter defaults or values", "UNSUPPORTED")
    defaults = {r["name"]: r["default"] for r in rows}
    values = {r["name"]: r["value"] for r in rows if r["value"] != r["default"]}
    tables = client.library("wavetable_status")["oscillators"]
    if len(tables) != 3 or any(not t.get("renderId") for t in tables):
        raise ErraSynthError("Missing wavetable identities", "UNSUPPORTED")
    routes = client.mod_list()
    state = {"defaultsId": digest(defaults), "controlCount": len(defaults), "nonDefault": values,
             "wavetables": {str(t["oscillator"]): t for t in tables},
             "routes": {str(r["slot"]): r for r in routes}}
    if len(state["routes"]) != len(routes) or len(state["wavetables"]) != 3:
        raise ErraSynthError("Ambiguous route or oscillator identity", "PROTOCOL")
    if hello["capabilities"].get("lfoShapes"):
        shapes = client.call(cmd="mod", action="lfo_shapes").get("shapes")
        if not valid_shapes(shapes):
            raise ErraSynthError("Incomplete LFO snapshot", "PROTOCOL")
        state["lfoShapes"] = shapes
    return state, defaults


def valid_shapes(shapes):
    return (isinstance(shapes, dict) and set(shapes) == {f"lfo_{i}" for i in range(1, 9)}
            and all(isinstance(shape, dict) and type(shape.get("smooth")) is bool
                    and isinstance(shape.get("points"), list) and len(shape["points"]) >= 2
                    and all(isinstance(point, list) and len(point) == 3
                            and all(type(n) in (float, int) for n in point)
                            for point in shape["points"])
                    for shape in shapes.values()))


def diff(before, after, defaults):
    def changes(a, b, fallback):
        result = {}
        for key in sorted(a.keys() | b.keys()):
            old, new = a.get(key, fallback.get(key)), b.get(key, fallback.get(key))
            if old != new:
                result[key] = {"before": old, "after": new}
        return result

    tracked = "lfoShapes" in before and "lfoShapes" in after
    curves = changes(before["lfoShapes"], after["lfoShapes"], {}) if tracked else None
    if curves:
        for source, change in curves.items():
            for label, state in (("targetsBefore", before), ("targetsAfter", after)):
                change[label] = sorted({r["destination"] for r in state["routes"].values()
                                        if r["source"] == source and r.get("active") and not r.get("bypass")})
    scope = ("Includes LFO points, powers and smoothing. Targets are active assignments, not proof of audible change. "
             if tracked else "LFO curves unavailable in one or both reports. ")
    return {"lfoShapes": curves,
            "parameters": changes(before["nonDefault"], after["nonDefault"], defaults),
            "wavetables": changes(before["wavetables"], after["wavetables"], {}),
            "routesBySlot": changes(before["routes"], after["routes"], {}),
            "scope": scope + "Excludes sample contents, pattern and user rack. "
                     "Changes do not establish causality."}


def validate_baseline(report, current):
    state = report.get("patchState")
    if (not isinstance(state, dict) or report.get("reportId") != report_id(report)
            or ("lfoShapes" in state and not valid_shapes(state["lfoShapes"]))
            or state.get("defaultsId") != current["defaultsId"]
            or any(not isinstance(state.get(k), dict) for k in ("nonDefault", "wavetables", "routes"))):
        raise ErraSynthError("Incomplete or changed report or incompatible defaults. "
                             "Pass the original tracked report unchanged.", "BAD_ARGUMENT")


def add_feedback(comparison, goals, before, after):
    results = {}
    for key, direction in goals.items():
        metric = comparison["metrics"].get(key)
        outcome = "inconclusive"
        if metric and metric["status"] == "clear_change":
            rising = metric["medianDelta"] > 0
            outcome = "matched" if rising == (direction == "higher") else "opposite"
        results[key] = {"requested": direction, "outcome": outcome}
    if results:
        comparison["directions"] = results
    comparison["signal"] = {"before": before.get("signal", "unknown"), "after": after["signal"]}
    comparison["audition"] = "Measurements only. Audition matched A/B audio for taste or style. No audio was heard."


def audition_edit(client, changes, options):
    """Use the exact raw values from the strict preview, including unit conversions."""
    rows = [{"name": name, "from": row["before"], "value": row["after"]}
            for name, row in changes.items() if row["after"] != row["before"]]
    if not 1 <= len(rows) <= 8:
        raise ErraSynthError("Audition requires 1..8 changed continuous controls.", "BAD_ARGUMENT")
    request = {"phrase": {k: v for k, v in options.items() if k != "wavDir"},
               "patchTrial": {"parameters": rows}}
    if "wavDir" in options:
        request["wavDir"] = options["wavDir"]
    return render_phrase(client, request)


def render_phrase(client, args):
    """One isolated performance. Only the engine holds the optional A clip."""
    if "offerPatch" in args and ("patchTrial" not in args or type(args["offerPatch"]) is not bool):
        raise ErraSynthError("offerPatch requires a boolean and patchTrial.", "BAD_ARGUMENT")
    trial = next((k for k in ("routeTrial", "patchTrial") if k in args), None)
    if trial and (not isinstance(args[trial], dict) or "comparePhrase" in args or args.get("keepReference")
                  or ("routeTrial" in args and "patchTrial" in args)):
        raise ErraSynthError("Choose one trial with phrase, without reference options.", "BAD_ARGUMENT")
    if (args.keys() - {"phrase", "keepReference", "comparePhrase", "wavDir", "instance", "isolated", "routeTrial", "patchTrial", "offerPatch"}
            or args.get("isolated", True) is not True or not isinstance(args["phrase"], dict)
            or type(args.get("keepReference", False)) is not bool
            or ("comparePhrase" in args and (not isinstance(args["comparePhrase"], str)
                or not args["comparePhrase"] or args.get("keepReference")))
            or ("wavDir" in args and (not isinstance(args["wavDir"], str) or not args["wavDir"]))):
        raise ErraSynthError("Use phrase with optional wavDir and either keepReference or comparePhrase.", "BAD_ARGUMENT")
    info = client.hello()
    if not info.get("capabilities", {}).get("phraseRender") or not info.get("instanceId"):
        raise ErraSynthError("This instrument does not support phraseRender.", "UNSUPPORTED")
    source = args["phrase"].get("source")
    if "source" in args["phrase"]:
        if source not in ("project", "demo") or args["phrase"].keys() - {"source", "tailSeconds"}:
            raise ErraSynthError("Use source project or demo with optional tailSeconds only.", "BAD_ARGUMENT")
        if info["capabilities"].get("rollPhrase") is not True:
            raise ErraSynthError("This instrument does not support rollPhrase.", "UNSUPPORTED")
    if trial and not info["capabilities"].get(trial):
        raise ErraSynthError("This instrument does not support " + trial, "UNSUPPORTED")
    if "offerPatch" in args and not info["capabilities"].get("offerPatch"):
        raise ErraSynthError("This instrument does not support offerPatch.", "UNSUPPORTED")
    request = {k: args[k] for k in ("phrase", "wavDir", "keepReference", "comparePhrase",
                                     "routeTrial", "patchTrial", "offerPatch") if k in args}
    reply = client.call(cmd="analyzeIsolated", timeout=120, **request)
    if source:
        perf = reply.get("performanceSource")
        if (not isinstance(perf, dict) or perf.get("source") != source
                or not perf.get("notes") or not perf.get("bodyFrames")):
            raise ErraSynthError("Missing or mismatched performance source.", "PROTOCOL")
    if (reply.get("instanceId") != info["instanceId"] or reply.get("renderer") != "isolated"
            or reply.get("phrase") != args["phrase"] or reply.get("includesUserRack") is not False
            or reply.get("warmupDiscarded") is not True or not reply.get("frames")
            or ("wavDir" in args and not reply.get("wav"))
            or (args.get("keepReference") and not reply.get("referenceId"))
            or (trial and (not isinstance(reply.get(trial), dict) or reply[trial].get("applied") is not False
                or any(reply[trial].get(k) != v for k, v in args[trial].items())
                or (trial == "patchTrial" and (not reply.get("sections")
                    or not isinstance(reply[trial].get("referenceSections"), list)
                    or len(reply[trial]["referenceSections"]) != len(reply["sections"])))
                or ("wavDir" in args and not reply.get("referenceWav"))))
            or ((trial or "comparePhrase" in args) and not reply.get("matchUnavailable")
                and (not reply.get("comparison") or ("wavDir" in args and
                     (not reply.get("matchedA") or not reply.get("matchedB")))))):
        raise ErraSynthError("Incomplete phrase response or different instrument.", "PROTOCOL")
    if args.get("offerPatch"):
        review = reply.get("review")
        if not isinstance(review, dict) or not (
                (reply.get("matchUnavailable") and review.get("state") == "unavailable")
                or (reply.get("comparison") and review.get("state") == "pending" and review.get("id"))):
            raise ErraSynthError("Missing or inconsistent patch review.", "PROTOCOL")
    return reply


def note_grid(client, args):
    axes = args["grid"]
    if (not isinstance(axes, dict) or axes.keys() - {"notes", "velocitiesMidi"}
            or args.keys() - {"grid", "seconds", "isolated", "wavDir", "raw", "instance"}
            or args.get("isolated", True) is not True or type(args.get("raw", False)) is not bool):
        raise ErraSynthError("Use grid with seconds, raw or wavDir only. Grid is isolated.", "BAD_ARGUMENT")
    seconds = args.get("seconds", 2)
    if type(seconds) not in (int, float) or not 0.05 <= seconds <= 5:
        raise ErraSynthError("Grid requires 0.05..5 seconds", "BAD_ARGUMENT")

    def axis(key, default, minimum):
        values = axes.get(key, default)
        if (not isinstance(values, list) or not 1 <= len(values) <= len(default)
                or any(type(x) is not int or not minimum <= x <= 127 for x in values)
                or sorted(set(values)) != values):
            raise ErraSynthError(
                f"grid.{key} requires 1..{len(default)} ascending unique MIDI integers "
                f"({minimum}..127). Split larger grids across calls.", "BAD_ARGUMENT")
        return values

    notes = axis("notes", [36, 48, 60, 72, 84], 0)
    velocities = axis("velocitiesMidi", [40, 80, 120], 1)
    grid = dict(notes=notes, velocitiesMidi=velocities)
    hello = client.hello()
    identity = hello.get("instanceId")
    if not identity or not hello.get("capabilities", {}).get("noteGrid"):
        raise ErraSynthError("This engine lacks isolated note grids", "UNSUPPORTED")
    if "wavDir" in args and (not isinstance(args["wavDir"], str) or not args["wavDir"]):
        raise ErraSynthError("Expected an existing absolute WAV directory", "BAD_ARGUMENT")
    options = {"wavDir": args["wavDir"]} if "wavDir" in args else {}
    batch = client.call(cmd="analyzeIsolated", timeout=120, seconds=seconds, grid=grid, **options)
    rows = batch.get("renders")
    expected = [(n, v) for n in notes for v in velocities]
    if (batch.get("instanceId") != identity or batch.get("grid") != grid
            or batch.get("renderer") != "isolated" or batch.get("includesUserRack") is not False
            or batch.get("warmupDiscarded") is not True
            or not isinstance(rows, list) or len(rows) != len(expected)):
        raise ErraSynthError("Incomplete grid or different instance", "PROTOCOL")

    summary = {"nearSilent": [], "atOrAboveFullScale": [], "byVelocity": []}
    points = []
    for row, (note, velocity) in zip(rows, expected):
        if (not isinstance(row, dict) or row.get("note") != note or row.get("velocityMidi") != velocity
                or type(row.get("velocity")) not in (float, int)
                or not math.isclose(row["velocity"], velocity / 127, abs_tol=1e-7)
                or ("wavDir" in args and not row.get("wav"))
                or row.get("sampleRate") != batch.get("sampleRate") or row.get("requestedSeconds") != seconds
                or any(type(row.get(k)) not in (float, int) or not math.isfinite(row[k]) or row[k] < 0
                       for k in ("fullPeak", "fullRms"))):
            raise ErraSynthError("Invalid grid measurement", "PROTOCOL")
        point = {k: row[k] for k in ("note", "velocityMidi", "fullPeak", "fullRms", "centroidHz",
                                      "attackMs", "stereoWidth", "wav") if k in row}
        peak, rms = row["fullPeak"], row["fullRms"]
        point["fullRmsDb"] = round(20 * math.log10(rms), 2) if rms else None
        if peak < 1e-5:
            summary["nearSilent"].append([note, velocity])
        if peak >= 1:
            summary["atOrAboveFullScale"].append([note, velocity])
        points.append(point)

    for v in velocities:
        sounding = [p for p in points if p["velocityMidi"] == v and p["fullPeak"] >= 1e-5 and p["fullRms"]]
        item = {"velocityMidi": v, "sounding": len(sounding), "spreadDb": None}
        if len(sounding) >= 2:
            ordered = sorted(sounding, key=lambda p: p["fullRms"])
            lo, hi = ordered[0], ordered[-1]
            item.update(lowestRmsNote=lo["note"], highestRmsNote=hi["note"],
                        spreadDb=round(20 * math.log10(hi["fullRms"] / lo["fullRms"]), 2))
        summary["byVelocity"].append(item)

    batch.update(seconds=seconds, summary=summary, level=2,
                 guidance="One held note per point from one snapshot, no user rack. Flags are [note, velocityMidi]. "
                          "Peak below 1e-5 or >=1 warrants review. Spread excludes near silence. "
                          "Recheck with isolated=true repeats=3 and velocity=velocityMidi/127. "
                          "Random phase, envelopes and key zones can affect readings. No taste verdict.")
    if not args.get("raw"):
        batch["renders"] = points
    return batch
