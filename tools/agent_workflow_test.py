"""Run against our disposable headless probe, never a user's existing patch."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import wave
from unittest.mock import patch

import errasynth_client as es
import errasynth_mcp as mcp


def registration_cases():
    # Simulate a peer touching an obsolete registration on the same port.
    with tempfile.TemporaryDirectory() as tmp, patch.object(es, "instance_dirs", return_value=[tmp]):
        current, stale = Path(tmp) / "11.json", Path(tmp) / "22.json"
        for path, pid, stamp in ((current, 11, 100), (stale, 22, 200)):
            path.write_text(json.dumps(dict(port=9876, pid=pid, token=f"fixture-{pid}")))
            os.utime(path, (stamp, stamp))
        with patch.object(es.Client, "call", return_value={"ok": True, "pid": 11}):
            client = es.Client(9876)
            client.hello()
            assert client.token == "fixture-11"
            assert not client._refresh_token()
            explicit = es.Client(9876, token="explicit")
            explicit.hello()
            assert explicit.token == "explicit"
        with patch.object(es, "_probe", return_value={"code": "TOO_MANY_CLIENTS"}):
            assert es.prune_cards()["removed"] == 0
        with patch.object(es, "_probe", return_value={"ok": True, "pid": 11}):
            assert es.prune_cards()["removed"] == 1
        assert current.exists() and not stale.exists()
    print("PASS newer stale card, confirmed owner, explicit client and ambiguous cleanup")


def compare_cases():
    def report(low, high, signal="all"):
        return dict(signal=signal, renderer="isolated", sampleRate=48000, instanceId="same",
                    repeats=3, bpm=120, settings={}, includesUserRack=False,
                    metrics={"centroidHz": dict(min=low, max=high, median=(low + high) / 2)})
    ref = report(265, 288)
    for low, high, expected in [(264, 287, "inconclusive"), (289, 290, "inconclusive"),
                                (340, 360, "clear_change"), (120, 156, "clear_change")]:
        result = mcp.compare_reports(ref, report(low, high))
        assert result["metrics"]["centroidHz"]["status"] == expected
    assert mcp.compare_reports(ref, report(0, 0, "none"))["status"] == "no_signal"
    assert mcp.compare_reports(ref, report(0, 90, "mixed"))["status"] == "inconclusive"
    print("PASS A/B overlap, small gap, separated ranges, silence and intermittent signal")
    assert mcp.feedback.digest({"a": 48000.0, "b": 0.125}) == mcp.feedback.digest({"b": 0.125, "a": 48000})
    assert mcp.feedback.digest(0.125) != mcp.feedback.digest(0.125000000000001)
    changed = report(-20, -18)
    for row in (ref, changed):
        row["metrics"]["sideToMidDb"] = row["metrics"].pop("centroidHz")
    ref["metrics"]["sideToMidDb"] = dict(min=-120, max=-120, median=-120)
    assert mcp.compare_reports(ref, changed)["metrics"]["sideToMidDb"]["status"] == "inconclusive"
    print("PASS equivalent JSON numbers, precision and undefined stereo ratio")


def legacy():
    class Old:
        def hello(self):
            return {}

        def library(self, action, library, path):
            return {"tables": ["Wavetables/%03d.wav" % i for i in range(300)]}
    # No call() on Old. Any attempt to send a fallback write fails this test.
    for request in (lambda: es.Client.batch_reply(Old(), {"osc_1_wave_frame": 42}, strict=True),
                    lambda: es.Client.performance(Old(), "start")):
        try:
            request()
        except es.ErraSynthError as error:
            assert error.code == "UNSUPPORTED"
        else:
            raise AssertionError("Missing capability was ignored")
    result = es.Client.wavetable_search(Old(), "299")
    assert result["total"] is None and result["truncated"] and result["count"] == 1
    assert "nextOffset" not in result
    for args in ({"action": "load", "oscillator": 1},
                 {"action": "save", "instance": "pid:123", "oscillator": 2},
                 {"action": "load", "instance": "port:123", "oscillator": 0}):
        try:
            mcp.tool_wavetable(args)
        except es.ErraSynthError as e:
            assert e.code == "BAD_ARGUMENT"
        else:
            raise AssertionError("an ambiguous write passed validation")
    try:
        mcp.tool_wave_frame(dict(op="set", instance="pid:123", oscillator=1, position=0, morph="hold"))
    except es.ErraSynthError as e:
        assert e.code == "BAD_ARGUMENT"
    else:
        raise AssertionError("an unpinned frame write passed validation")
    print("PASS capped legacy search and write guards")


def check_batch_surfaces(client, rpc, command):
    target = "port:%d" % client.port
    session = command + ["--session", str(client.port), client.hello()["instanceId"]]
    cli = [sys.executable, "-B", str(Path(__file__).with_name("errasynth.py"))]
    address = ["--port", str(client.port)]
    env = dict(os.environ, PYTHONUTF8="1")
    env.pop("ERRA_SYNTH_PORT", None)

    def invoke(cmd, expected=0, payload=None):
        proc = subprocess.run(cmd, input=json.dumps(payload), encoding="utf-8", env=env,
                              capture_output=True, timeout=15)
        assert proc.returncode == expected, (cmd, proc.stdout, proc.stderr)
        return json.loads(proc.stdout)

    guide = invoke(cli + ["info"] + address)["cli"]
    assert "--strict" in guide["batch"] and "performance" in guide
    assert invoke(cli + ["performance", "start"], 2)["code"] == "BAD_ARGUMENT"
    assert not invoke(cli + ["performance"] + address)["enabled"]
    assert invoke(cli + ["performance", "start"] + address)["enabled"]
    try:
        assert invoke(session + ["performance"])["enabled"]
    finally:
        assert not invoke(cli + ["performance", "stop"] + address)["enabled"]

    name = "osc_1_wave_frame"
    original = client.get(name)
    value = 42 if original != 42 else 43
    pairs = [f"{name}={value}", "zz_bad_control=1"]
    values = {name: value, "zz_bad_control": 1}
    def failures(strict):
        flags = ["--strict"] if strict else []
        args = dict(strict=strict, values=values)
        yield invoke(cli + ["setmany"] + flags + pairs + address, 3)
        yield invoke(session + ["set_parameters", "--stdin"], 2, args)
        reply = rpc("tools/call", name="set_parameters", arguments=dict(instance=target, **args))
        assert reply["isError"]
        yield reply["structuredContent"]

    before = client.undo("info")
    for failure in failures(True):
        assert failure["code"] == "BAD_ARGUMENT" and not failure["applied"] and failure["errors"], failure
        assert client.get(name) == original and client.undo("info") == before
    for failure in failures(False):
        assert failure["code"] == "PARTIAL_WRITE" and failure["applied"][name] == value, failure
        assert failure["errors"] and client.get(name) == value
        client.set(name, original)
    batch = cli + ["setmany", "--strict"] + address
    for bad in ([pairs[0], pairs[0]], [name + "=NaN"]):
        assert invoke(batch + bad, 3)["code"] == "BAD_ARGUMENT" and client.get(name) == original
    assert invoke(batch + pairs[:1])["applied"][name] == value and client.get(name) == value
    client.set(name, original)
    print("PASS CLI, session and MCP batch errors, strict writes and callback timing")


def test(probe, server, query, command):
    port = int(probe.stdout.readline().strip().split()[-1])
    target = "port:%d" % port
    c = es.Client(port)
    assert c.hello()["pid"] == probe.pid
    def rpc(method, **params):
        server.stdin.write(json.dumps(dict(jsonrpc="2.0", id=1, method=method, params=params)) + "\n")
        server.stdin.flush()
        return json.loads(server.stdout.readline())["result"]

    def call(name, **args):
        result = rpc("tools/call", name=name, arguments=dict(instance=target, **args))
        assert not result.get("isError"), result
        return json.loads(result["content"][0]["text"])

    init = rpc("initialize")
    assert init["serverInfo"]["version"] == mcp.SERVER_VERSION
    assert "wavetable" in init["instructions"] and "resources" in init["capabilities"]
    entries = rpc("resources/list")["resources"]
    assert {r["uri"] for r in entries} == set(mcp.GUIDES)
    for entry in entries:
        data = rpc("resources/read", uri=entry["uri"])["contents"][0]
        assert data["uri"] == entry["uri"] and data["text"].startswith("#")
    assert not rpc("resources/templates/list")["resourceTemplates"]
    tools = {t["name"] for t in rpc("tools/list")["tools"]}
    assert tools == set(mcp.SOUND_TOOLS) - {"listen"}
    status = call("get_status")
    assert status["target"] == target and status["guide"]["tableReadback"]
    assert "design" not in status
    prefixes = ["osc_1_", "filter_1_", "lfo_1_", "osc_1_wave_"]
    all_rows = call("list_parameters")["parameters"]
    grouped = call("list_parameters", prefixes=prefixes)["parameters"]
    expected = {r["name"]: r for r in all_rows if r["name"].startswith(tuple(prefixes))}
    assert len(grouped) == len(expected) and {r["name"]: r for r in grouped} == expected
    assert "osc_1_wave_frame" in expected
    assert grouped == list({r["name"]: r for p in prefixes for r in all_rows if r["name"].startswith(p)}.values())
    if status["capabilities"].get("parameterPrefixes"):
        reply = c.call(cmd="list", prefixes=prefixes)
        assert reply["count"] == len(expected) and reply["params"] == list(expected.values())
        for invalid in ([], [""], [1], ["osc_"] * 9):
            assert c.raw(dict(cmd="list", prefixes=invalid)).get("code") == "BAD_ARGUMENT"
        assert c.raw(dict(cmd="list", prefix="osc_", prefixes=prefixes)).get("code") == "BAD_ARGUMENT"
        print("PASS grouped wire query, ordering and invalid prefixes")
    print("PASS exact parameter metadata and values", len(grouped), "of", len(all_rows))
    discovery = call("list_instances")
    if discovery["count"] == 1:
        assert discovery["state"] == "ready", discovery
        assert discovery["patch"]["oscillators"] == status["oscillators"]
        assert discovery["patch"]["capabilities"]["strictBatch"]
    else:
        assert discovery["state"] == "choose" and "patch" not in discovery
    assert "patch" not in call("list_instances", no_current=True)
    print("PASS first-call MCP discovery and minimal mode")
    assert not status["feedback"]["liveCapture"]
    measured = call("analyze_preset", note=45, seconds=0.6, repeats=3)
    assert measured["warmupDiscarded"] and measured["repeats"] == 3
    hz = measured["metrics"]["centroidHz"]
    assert hz["min"] <= hz["median"] <= hz["max"]
    assert "centroidHz" in call("analyze_preset", note=45, seconds=0.6)
    print("PASS resources, text-only feedback and repeat analysis")
    before = status["oscillators"]
    assert len(before) == 3
    page = call("wavetable", action="search", limit=1)
    if page["truncated"]:
        second = call("wavetable", action="search", offset=page["nextOffset"], limit=1)
        assert second["tables"] != page["tables"] and second["total"] == page["total"]
    print("PASS stdio discovery and pagination, library entries", page["total"])
    def reject(name, **args):
        result = rpc("tools/call", name=name, arguments=dict(instance=target, **args))
        assert result.get("isError"), result

    if status["capabilities"].get("callbackMeter"):
        assert not call("performance")["enabled"]
        assert call("performance", action="start")["enabled"]
        time.sleep(0.15)
        result = call("performance", action="stop")
        assert result["blocks"] > 0 and result["sampleRate"] == 48000
        assert result["blockSize"] == 256 and result["windowBlocks"] == result["blocks"]
        assert result["windowLoadPct"]["p99"] <= result["peakLoadPct"]
        assert not result["midiBufferMoves"]
        print("PASS per-instance MCP callback meter")
        check_batch_surfaces(c, rpc, command)
    assert c.hello()["capabilities"]["isolatedAnalysis"]
    isolated = call("analyze_preset", seconds=0.6, note=45, repeats=3, isolated=True)
    assert isolated["renderer"] == "isolated" and isolated["bpm"] == 120
    ab = call("analyze_preset", compareTo=isolated)
    assert ab["settings"] == isolated["settings"] and ab["sampleRate"] == 48000
    assert ab["comparison"]["metrics"]["centroidHz"]["status"] in ("clear_change", "inconclusive")
    reject("analyze_preset", compareTo=isolated, note=46)
    reject("analyze_preset", compareTo=dict(isolated, instanceId="stale"))
    reject("analyze_preset", compareTo=dict(isolated, sampleRate=44100))
    reject("analyze_preset", compareTo=dict(isolated, bpm=90))
    reject("analyze_preset", compareTo=measured)
    reject("analyze_preset", compareTo=isolated, path="never-import")
    print("PASS isolated MCP repeat analysis and A/B guards")
    reject("analyze_preset", trackChanges=True, repeats=1, isolated=True)
    reject("analyze_preset", trackChanges=True, repeats=3)
    reject("analyze_preset", compareTo=isolated, directions={"taste": "higher"})
    reject("analyze_preset", compareTo=isolated, trackChanges=True)
    tracking = call("analyze_preset", isolated=True, seconds=.6, repeats=3, trackChanges=True)
    reject("analyze_preset", compareTo=dict(tracking, reportId="stale"))
    assert tracking["patchState"]["controlCount"] == len(all_rows)
    level = c.get("osc_1_level")
    try:
        c.set("osc_1_level", 0.2)
        quiet = call("analyze_preset", compareTo=tracking, directions={"rmsDb": "lower"})
        diff = quiet["comparison"]["changes"]
        assert diff["parameters"]["osc_1_level"] == {"before": level, "after": c.get("osc_1_level")}
        assert quiet["comparison"]["directions"]["rmsDb"]["outcome"] == "matched"
        c.set("osc_1_level", 0)
        silent = call("analyze_preset", compareTo=quiet, directions={"rmsDb": "lower"})
        assert silent["comparison"]["status"] == "no_signal"
        assert silent["comparison"]["directions"]["rmsDb"]["outcome"] == "inconclusive"
    finally:
        c.set("osc_1_level", level)
    restored = call("analyze_preset", compareTo=quiet, directions={"rmsDb": "lower"})
    assert restored["comparison"]["changes"]["parameters"]["osc_1_level"]["after"] == level
    assert restored["comparison"]["directions"]["rmsDb"]["outcome"] == "opposite"
    print("PASS tracked control precision, return to default, chained reports and silence")
    # Simulate a competing edit immediately after the warmup on the disposable probe.
    analyze = c.analyze
    def concurrent_edit(**kwargs):
        result = analyze(**kwargs)
        c.set("osc_1_level", .3)
        return result
    try:
        with patch.object(mcp, "get_client", return_value=c), patch.object(c, "analyze", concurrent_edit):
            try:
                mcp.tool_analyze_preset(dict(isolated=True, seconds=.3, repeats=3, trackChanges=True))
            except es.ErraSynthError as error:
                assert error.code == "PATCH_BUSY", error
            else:
                raise AssertionError("A mid-analysis edit went undetected")
    finally:
        c.set("osc_1_level", level)
    print("PASS rejected an edit during measurement")
    long = call("analyze_preset", seconds=14.25, note=45, repeats=1, isolated=True)
    segments = long["segments"]
    assert len(segments) == 15 and segments[-1]["frames"] == 12000
    assert sum(s["frames"] for s in segments) == 684000
    assert all(s["startSeconds"] == i and "fullRms" in s for i, s in enumerate(segments))
    print("PASS 14.25s continuous analysis with fractional tail")
    current = c.get("osc_1_wave_frame")
    alternate = 91 if current != 91 else 92
    other = c.get("osc_2_wave_frame")
    undo_before = c.undo("info")
    for bad in ({"zz_bad_control": 1}, {"osc_2_wave_frame": 9999}, {"osc_2_wave_frame": "1e-"},
                {"osc_2_wave_frame": None}):
        reject("set_parameters", strict=True, values={"osc_1_wave_frame": alternate, **bad})
        assert c.get("osc_1_wave_frame") == current and c.get("osc_2_wave_frame") == other
        assert c.undo("info") == undo_before
    values = {"osc_1_wave_frame": alternate, "osc_2_wave_frame": 74 if other != 74 else 75}
    assert call("set_parameters", strict=True, values=values) == values
    second_batch = {"osc_1_wave_frame": alternate + 1}
    assert call("set_parameters", strict=True, values=second_batch) == second_batch
    assert call("undo", action="undo")["changed"]
    assert all(c.get(k) == v for k, v in values.items())
    assert call("undo", action="undo")["changed"]
    assert c.get("osc_1_wave_frame") == current and c.get("osc_2_wave_frame") == other
    assert call("undo", action="redo")["changed"]
    assert all(c.get(k) == v for k, v in values.items())
    assert call("undo", action="undo")["changed"]
    print("PASS strict batch rejects without changes, grouped undo and redo")
    reject("set_parameters", values={"osc_1_wave_frame": current, "not_a_synth_knob_123": 1})
    assert c.get("osc_1_wave_frame") == current
    reject("analyze_preset", repeats=2)
    reject("listen", wav="disabled.wav")
    ranked = call("wavetable", action="search", rank="bright", limit=5)
    scores = [ranked["features"][t]["centroidHarmonic"] for t in ranked["tables"]]
    assert scores == sorted(scores, reverse=True)
    assert call("wavetable")["oscillators"] == before
    reject("wavetable", action="generate", oscillator=1, harmonics=[0])
    reject("wavetable", action="generate", oscillator=1, harmonics=[1], frames=8)
    assert call("wavetable")["oscillators"] == before
    generated = call("wavetable", action="generate", oscillator=1, harmonics=[1],
                     endHarmonics=[1, 0.7, 0.45, 0.35], frames=16)
    assert generated["renderChanged"] and generated["keyframes"] == 16
    assert generated["readback"]["frames"] > 1
    assert call("wavetable")["oscillators"][1:] == before[1:]
    time.sleep(0.35)
    assert call("undo", action="undo")["changed"]
    assert call("wavetable")["oscillators"] == before
    assert call("undo", action="redo")["changed"]
    assert call("wavetable")["oscillators"][0] == generated["readback"]
    print("PASS ranked search, generation validation, undo and redo")

    def frame(position, op="get", **kwargs):
        return call("wave_frame", oscillator=1, position=position, op=op, **kwargs)

    base = frame(0, includeSamples=True)
    assert len(base["samples"]) == 2048 and len(base["positions"]) == 16
    assert 128 not in base["positions"]
    rev = base["revision"]
    for invalid in [{"partials": [{"bin": 1024, "amplitude": 1}]},
                    {"partials": [{"bin": 1, "phaseDeg": 181}]},
                    {"partials": [{"bin": 1, "phaseDeg": 0}]*2},
                    {"samples": [1]}, {"insert": True}, {"morph": "unknown"}]:
        reject("wave_frame", op="set", oscillator=1, position=0, revision=rev, **invalid)
    reject("wave_frame", op="set", oscillator=1, position=128, revision=rev, samples=base["samples"])
    reject("wave_frame", op="set", oscillator=1, position=0, morph="time")
    edits = dict(insert=True, partials=[{"bin": 2, "amplitude": 0.25, "phaseDeg": 90}], morph="time")
    original_mid = frame(128)
    preview = frame(128, "preview", **edits)
    assert frame(128) == original_mid and not preview["applied"]
    assert call("wavetable")["oscillators"][0] == generated["readback"]
    time.sleep(0.35)
    written = frame(128, "set", revision=rev, **edits)
    mid = frame(128)
    assert mid["isKeyframe"] and mid["positions"] == written["positions"]
    assert written["revision"] == mid["revision"] != rev
    assert mid["spectrum"] == preview["spectrum"] and mid["morph"] == "time"
    assert abs(mid["spectrum"][1]["amplitude"] - 0.25) < 1e-5
    assert abs(mid["spectrum"][1]["phaseDeg"] - 90) < 1e-4
    assert abs(mid["spectrum"][0]["amplitude"] - original_mid["spectrum"][0]["amplitude"]) < 1e-5
    assert frame(0, includeSamples=True)["samples"] == base["samples"]
    reject("wave_frame", op="set", oscillator=1, position=0, revision=rev, morph="hold")
    assert frame(128) == mid
    check = call("analyze_preset", seconds=1, isolated=True)
    assert check["renderer"] == "isolated" and check["fullPeak"] > 0
    assert frame(128) == mid
    changed = call("wavetable")["oscillators"]
    assert changed[0] != generated["readback"] and changed[1:] == before[1:]
    time.sleep(0.35)
    assert call("undo", action="undo")["changed"]
    assert call("wavetable")["oscillators"][0] == generated["readback"]
    assert call("undo", action="redo")["changed"]
    assert call("wavetable")["oscillators"] == changed
    with tempfile.TemporaryDirectory() as tmp:
        path = str(Path(tmp) / "edited.errasynth")
        old = c.hello()["preset"]
        assert c.hello()["capabilities"]["saveSnapshot"]
        reject("save_preset", path=path, snapshot=True, author="unexpected")
        reject("save_preset", path=path + ".vital", snapshot=True)
        assert call("save_preset", path=path, snapshot=True)["snapshot"]
        original_bytes = Path(path).read_bytes()
        reject("save_preset", path=path, snapshot=True)
        reject("save_preset", path=path, snapshot=True, overwrite=True)
        assert c.hello()["preset"] == old and original_bytes == Path(path).read_bytes()
        assert frame(128) == mid
        print("PASS non-renaming snapshot and overwrite refusal")
        phase = frame(128, "set", revision=frame(128)["revision"], partials=[{"bin": 2, "phaseDeg": -45}])
        assert abs(phase["spectrum"][1]["amplitude"] - 0.25) < 1e-5
        assert abs(frame(128)["spectrum"][1]["phaseDeg"] + 45) < 1e-4
        c.import_preset(path)
        assert frame(128) == mid
        assert call("wavetable")["oscillators"] == changed
    held = frame(128, "set", revision=frame(128)["revision"], morph="hold")
    assert frame(129)["spectrum"] == mid["spectrum"]
    replaced = frame(128, "set", revision=held["revision"], samples=base["samples"], morph="spectral")
    assert replaced["morph"] == "spectral"
    assert frame(128, includeSamples=True)["samples"] == base["samples"]
    print("PASS source frames, preview, stale revisions, partials, phase, morph, undo and redo")

    curve = [[0, 0], [0.25, 1, -3], [1, 0]]
    original = call("lfo_shape", lfo=2)
    reject("lfo_shape", op="set", lfo=2, points=[[0, 0], [0, 1], [1, 0]])
    reject("lfo_shape", op="set", lfo=2, points=[[0, 0], [1, 1.1]])
    preview = call("lfo_shape", op="preview", lfo=2, points=curve)
    assert call("lfo_shape", lfo=2) == original
    assert preview["levels"][0] == 0 and preview["levels"][8] == 1
    actual = call("lfo_shape", op="set", lfo=2, points=curve)
    assert preview["levels"] == actual["levels"] == call("lfo_shape", lfo=2)["levels"]
    time.sleep(0.35)
    assert call("undo", action="undo")["changed"]
    assert call("lfo_shape", lfo=2) == original
    assert call("undo", action="redo")["changed"]
    assert call("lfo_shape", lfo=2)["levels"] == preview["levels"]
    print("PASS LFO bounds, preview isolation, axis, readback, undo and redo")
    if query:
        matches = call("wavetable", action="search", query=query)
        assert matches["tables"], "choose an existing multi-frame wavetable with --query"
        args = dict(action="load", oscillator=1, path=matches["tables"][0])
        first = call("wavetable", **args)
        assert first["renderChanged"] and first["readback"]["frames"] > 1
        assert call("wavetable", **args)["renderChanged"] is False
        assert call("wavetable")["oscillators"][1:] == before[1:]
        call("connect_modulation", source="lfo_1", destination="osc_1_wave_frame", amount=0.2)
        assert call("get_status")["routes"] > status["routes"]
        call("connect_modulation", source="lfo_1", destination="filter_1_cutoff", amount=0.1)
        routes = c.mod_list()
        # Mod edits commit after the processor's 150 ms quiet period.
        time.sleep(0.4)
        undo = c.undo("info")
        state = call("get_status", design=True)
        design = state["design"]
        assert design["connections"] == routes and state["routes"] == len(routes)
        assert {"osc_1_wave_frame", "filter_1_cutoff"} <= set(design["sharedSources"]["lfo_1"])
        assert state["oscillators"] == c.oscillator_status()
        path = design["signalPath"]
        for name, dest in path["destinations"].items():
            row = c.call(cmd="get", name=name)
            assert dest["value"] == row["value"] and dest["label"] == row["labels"][int(row["value"])]
        assert path["filters"] == c.get_many(list(path["filters"]))
        time.sleep(0.4)  # Detect an unintended deferred edit from design reads too.
        after = c.undo("info")
        assert undo == after, (undo, after)
        assert routes == c.mod_list(), (routes, c.mod_list())
        print("PASS load, repeat, sibling isolation, LFO routing and read-only design context")
    with tempfile.TemporaryDirectory() as tmp:
        for active in (False, True):
            if active:
                c.note_on(33)
            try:
                result = c.listen_to_wav(str(Path(tmp) / "probe.wav"), seconds=1)
            finally:
                if active:
                    c.note_off(33)
            with wave.open(result["wav"]) as audio:
                assert audio.getnframes() == result["frames"]
            assert result["ended"] and result["receivedFrames"]
            assert result["signalDetected"] == active
            assert result["expectedFrames"] == 48000
            assert result["shortfallFrames"] <= 512 and not result["dropped"], result
            print("PASS live", active, result["frames"], "peak", result["peak"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe", help="path to the ErraAgentProbe executable")
    parser.add_argument("--query", help="optional distinctive multi-frame table name")
    parser.add_argument("--bridge", help="test the packaged Windows server instead of the source script")
    args = parser.parse_args()
    legacy()
    registration_cases()
    compare_cases()
    env = dict(os.environ, ERRASYNTH_HEARING="0", ERRASYNTH_PROFILE="sound", PYTHONUTF8="1")
    probe = subprocess.Popen([args.probe], stdout=subprocess.PIPE, text=True)
    try:
        command = [args.bridge] if args.bridge else [sys.executable, "-B", mcp.__file__]
        if args.bridge:
            env["PATH"] = os.path.join(os.environ["SystemRoot"], "System32")
        server = subprocess.Popen(command, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, env=env, encoding="utf-8")
        try:
            test(probe, server, args.query, command)
        finally:
            server.stdin.close()
            server.wait(timeout=10)
    finally:
        probe.terminate()
        probe.wait(timeout=10)
