"""Stateless, lossless base-control and routing comparisons across Bridge processes."""
import hashlib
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
    return state, defaults


def diff(before, after, defaults):
    def changes(a, b, fallback):
        result = {}
        for key in sorted(a.keys() | b.keys()):
            old, new = a.get(key, fallback.get(key)), b.get(key, fallback.get(key))
            if old != new:
                result[key] = {"before": old, "after": new}
        return result

    return {"parameters": changes(before["nonDefault"], after["nonDefault"], defaults),
            "wavetables": changes(before["wavetables"], after["wavetables"], {}),
            "routesBySlot": changes(before["routes"], after["routes"], {}),
            "scope": "Base controls, rendered table identities and route slots only. "
                     "Does not cover LFO shape points, sample contents, pattern or user rack. "
                     "Changes do not establish causality."}


def validate_baseline(report, current):
    state = report.get("patchState")
    if (not isinstance(state, dict) or report.get("reportId") != report_id(report)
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
