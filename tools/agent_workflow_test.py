"""Run against our disposable headless probe, never a user's existing patch."""
import argparse
import json
import math
import os
from pathlib import Path
import socket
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


def effect_cases():
    chain = {"order": ["delay", "reverb"], "enabled": ["reverb"], "bypassed": True}
    caps = {"oscillators": False, "effectChain": True, "waveRank": True}

    class FX:
        port = 9100

        def readout(self, name):
            assert name == "effect_chain_order"
            return {"effectChain": chain}

        def mod_list(self):
            return []

        def schema(self):
            return [{"name": "bypass", "value": 1, "default": 0}]

    client = FX()
    with patch.object(mcp, "get_client") as get:
        get.return_value.hello.return_value = {"capabilities": caps}
        for name, args in (("play_note", {}), ("all_notes_off", {}), ("pattern", {}),
                           ("analyze_preset", {}), ("export_result", {"wav": "unused.wav"}),
                           ("wave_frame", {"position": 0, "oscillator": 1}),
                           ("wavetable", {"action": "generate", "oscillator": 1, "instance": "port:9100"})):
            try:
                mcp.TOOLS_BY_NAME[name]["handler"](args)
            except es.ErraSynthError as error:
                assert error.code == "UNSUPPORTED", (name, error)
            else:
                raise AssertionError(name)
    for name in set(mcp.SOUND_TOOLS) - mcp.INSTRUMENT_TOOLS:
        original = json.dumps(mcp.TOOLS_BY_NAME[name]["inputSchema"])
        schema = mcp._session_tool(name, True)["inputSchema"]
        assert json.dumps(mcp._session_tool(name, False)["inputSchema"]) == original
        if name == "wavetable":
            assert schema["properties"]["action"]["enum"] == ["search"]
            assert "oscillator" not in schema["properties"]
        if name == "readout":
            assert "windowMs" not in schema["properties"]
    info = mcp._first_patch(client, {"pluginKind": "effect", "capabilities": caps})
    assert info["effectChain"] == chain and info["oscillators"] == []
    assert "oscillator" not in " ".join(info["workflow"])
    info["design"] = {}
    mcp._read_patch(client, caps, info, design=True)
    assert info["design"] == {"connections": [], "sharedSources": {}}
    assert not mcp._preflight(client, caps, info)["missing"]
    with patch.object(client, "readout", return_value={}):
        mcp._read_patch(client, caps, info)
        assert info["unavailable"] == {"effectChain": "PROTOCOL"}
        assert mcp._preflight(client, caps, info)["missing"] == ["effectChain"]
    print("PASS effect-only discovery, routing, missing chain and preflight")


def shared_pid_cases():
    # Keep the first instance alive as siblings appear and disappear.
    first = es.Instance(123, 9101)
    second = es.Instance(123, 9102)
    mcp.reset_client()
    with patch.dict(os.environ, {"ERRA_SYNTH_PID": "123", "ERRA_SYNTH_PORT": ""}), \
         patch.object(es, "_read_card", return_value=first) as resolve, \
         patch.object(es, "token_for_port", return_value=""), \
         patch.object(es.Client, "hello", return_value={"pid": 123}), \
         patch.object(es.Client, "set") as write:
        assert mcp.get_client("pid:123").port == mcp.get_client().port == first.port
        resolve.side_effect = es.ErraSynthError("multiple matches", "AMBIGUOUS_INSTANCE")
        for spec in ("pid:123", None, "123"):
            marker = mcp._instance_spec.set(spec)
            try:
                mcp.tool_set_parameter(dict(name="osc_1_wave_frame", value=42))
            except es.ErraSynthError as error:
                assert error.code == "AMBIGUOUS_INSTANCE"
            else:
                raise AssertionError("cached PID selected an arbitrary track")
            finally:
                mcp._instance_spec.reset(marker)
        write.assert_not_called()
        assert mcp.get_client("port:9101").port == first.port
        assert mcp.get_client("port:9102").port == second.port
        resolve.side_effect = None
        resolve.return_value = second
        assert mcp.get_client("pid:123").port == mcp.get_client().port == second.port
    mcp.reset_client()
    print("PASS MCP resolves shared host PID on every call and keeps explicit ports independent")


def identity_cases():
    # Only fixtures. Do not discover or connect to any user's instances.
    writes = []
    identities = {9101: "A", 9102: "B"}

    def talk(port, request, **kwargs):
        if port == 9102:
            raise es.ErraSynthError("busy sibling", "TIMEOUT")
        identity = identities[port]
        if request.get("expectedInstanceId", identity) != identity:
            return dict(ok=False, error="instance changed")
        if request["cmd"] == "set":
            writes.append((identity, request.get("expectedInstanceId")))
        return dict(ok=True, pid=123, instanceId=identity, value=request.get("value"))

    def edit(spec, expected=None):
        marker = mcp._instance_spec.set(spec)
        try:
            mcp.tool_set_parameter(dict(name="osc_1_wave_frame", value=42))
        except es.ErraSynthError as e:
            assert e.code == expected, e
        else:
            assert expected is None, spec
        finally:
            mcp._instance_spec.reset(marker)

    mcp.reset_client()
    with tempfile.TemporaryDirectory() as tmp, patch.object(es, "instance_dirs", return_value=[tmp]), \
         patch.object(es, "_talk", side_effect=talk), \
         patch.dict(os.environ, {"ERRA_SYNTH_PID": "123", "ERRA_SYNTH_PORT": ""}):
        Path(tmp, "123.json").write_text(json.dumps(dict(pid=123, port=9101)))
        sibling = Path(tmp, "123-9102-B.json")
        sibling.write_text(json.dumps(dict(pid=123, port=9102)))
        for spec in ("pid:123", None, "123"):
            edit(spec, "AMBIGUOUS_INSTANCE")
        sibling.unlink()
        edit("pid:123")
        edit("port:9101")
        identities[9101] = "C"
        for spec in ("port:9101", "port:9101", "pid:123"):
            edit(spec, "STALE_INSTANCE")
        assert writes == [("A", "A"), ("A", "A")], writes
        mcp.tool_list_instances({"no_current": True})
        edit("port:9101")
        assert writes[-1] == ("C", "C")
        identities[9101] = "D"
        mcp.tool_list_instances({"no_current": True})
        identities[9101] = "E"
        edit("port:9101", "STALE_INSTANCE")
        # The same PID can reopen on a different port after discovery.
        identities[9103] = "F"
        Path(tmp, "123.json").write_text(json.dumps(dict(pid=123, port=9103)))
        edit("pid:123", "STALE_INSTANCE")
        with patch.dict(os.environ, {"ERRA_SYNTH_PID": ""}):
            edit(None, "STALE_INSTANCE")
        assert len(writes) == 3
    mcp.reset_client()
    print("PASS busy sibling and recycled port require a confirmed instance")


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


def grid_cases():
    class Fixture:
        def hello(self):
            return dict(instanceId="same", capabilities={"noteGrid": True})

        def call(self, grid, seconds, **kwargs):
            readings = [dict(note=n, velocityMidi=64, velocity=64/127, fullPeak=p, fullRms=p / 2,
                             requestedSeconds=seconds, sampleRate=48000)
                        for n, p in [(36, 0), (48, .5), (60, 1)]]
            return dict(grid=grid, renderer="isolated", includesUserRack=False, instanceId="same", warmupDiscarded=True,
                        sampleRate=48000, renders=readings)

    args = dict(grid=dict(notes=[36, 48, 60], velocitiesMidi=[64]))
    summary = mcp.feedback.note_grid(Fixture(), args)["summary"]
    assert summary["nearSilent"] == [[36, 64]] and summary["atOrAboveFullScale"] == [[60, 64]]
    assert summary["byVelocity"] == [dict(velocityMidi=64, sounding=2, spreadDb=6.02,
                                           lowestRmsNote=48, highestRmsNote=60)]
    with patch.object(Fixture, "hello", return_value={}):
        try:
            mcp.feedback.note_grid(Fixture(), args)
        except es.ErraSynthError as error:
            assert error.code == "UNSUPPORTED"
        else:
            raise AssertionError("legacy engine accepted a grid")
    print("PASS grid full-scale and silence thresholds, spread and legacy refusal")


def frame_window_cases():
    name = "osc_1_wave_frame"
    for bad in (True, 0, -1, 99, 3001, 500.5, "1000", None):
        try:
            mcp.tool_readout(dict(name=name, windowMs=bad))
        except es.ErraSynthError as error:
            assert error.code == "BAD_ARGUMENT"
        else:
            raise AssertionError(bad)
    a = dict(raw=1, driven=4, sourceFrame=dict(frames=5, mode="blend", position=4, heldTail=False))
    b = dict(raw=1, driven=7, sourceFrame=dict(frames=5, mode="blend", position=4, heldTail=True))
    sample = mcp._frame_window([a, b], 100)
    assert sample["heldTailSamples"] == 1 and sample["positionRange"] == [4, 4]
    assert sample["drivenRange"] == [4, 7] and sample["rawRange"] == [1, 1]
    for change in (dict(frames=9), dict(mode="stepped")):
        sample = mcp._frame_window([a, dict(b, sourceFrame=dict(b["sourceFrame"], **change))], 100)
        assert sample["incomplete"] == "frameCountOrModeChanged" and "positionRange" not in sample
    missing = dict(raw=1, driven=7, sourceFrameUnavailable="messageThreadUnavailable")
    with patch.object(mcp, "get_client") as get:
        get.return_value.readout.return_value = missing.copy()
        sample = json.loads(mcp.tool_readout(dict(name=name, windowMs=3000)))["frameWindow"]
        get.return_value.readout.assert_called_once_with(name)
        assert sample["incomplete"] == missing["sourceFrameUnavailable"] and sample["frameSamples"] == 0
        assert "heldTailSamples" not in sample
    print("PASS bounded observation, exact endpoint, mode change, resize and unavailable source")


def frame_check_cases():
    name = "osc_1_wave_frame"
    controls = {name: 0}
    row = dict(oscillator=1, frames=1, controls=controls)
    route = dict(destination=name, source="lfo_1", active=True, bypass=True)
    assert mcp._frame_checks([row], []) == []
    assert mcp._frame_checks(None, [route]) == []
    assert mcp._frame_checks([dict(oscillator=1)], [route]) == []
    assert mcp._frame_checks([row], [route]) == [
        dict(parameter=name, lastFrame=0, issues=["singleFrame", "allFrameRoutesBypassed"])]
    row["frames"] = 17
    controls.update(osc_1_wave_frame=16.25, osc_1_frame_blend=1, osc_1_spectral_morph_type=3)
    checks = mcp._frame_checks([row], [route, dict(route, bypass=False)])
    assert checks == [dict(parameter=name, lastFrame=16, issues=["basePastEnd", "blendPausedBySpectralMorph"])]
    controls.update(osc_1_wave_frame=16, osc_1_frame_blend=0)
    assert mcp._frame_checks([row], None) == []
    print("PASS frame checks for incomplete reads, last frame, morphs and bypassed routes")


def preflight_cases():
    class ReadOnly:
        def schema(self):
            return [dict(name="sample_on", default=0, value=0)]

        def sample(self, action):
            assert action == "zones"
            return {"count": 2}

    info = dict(preset="Init", routes=0, patternNotes=0,
                oscillators=[dict(renderId=str(i)) for i in range(3)])
    report = mcp._preflight(ReadOnly(), {}, info)
    assert report["initialization"] == "defaultsOnly" and report["sampleZones"] == 2
    assert report["unsavedChanges"] == report["fullRestore"] == "unknown"
    assert report["snapshotSupported"] is None
    info.update(patternNotes=3, routes=1)
    report = mcp._preflight(ReadOnly(), {}, info)
    assert report["observed"] == ["routes", "patternNotes"] and report["initialization"] == "contentObserved"
    with patch.object(ReadOnly, "schema", return_value=[{}]), patch.object(
            ReadOnly, "sample", side_effect=es.ErraSynthError("busy", "PATCH_BUSY")):
        report = mcp._preflight(ReadOnly(), {}, info)
        assert report["action"] == "inspectBeforeEditing" and report["sampleZones"] is None
        assert info["unavailable"] == dict(parameterDefaults="PROTOCOL", sampleZones="PATCH_BUSY")
    print("PASS partial reads, Init label, pattern, routes and disabled sample zones")


def legacy():
    class Old:
        def hello(self):
            return {}

        def library(self, action, library, path):
            return {"tables": ["Wavetables/%03d.wav" % i for i in range(300)]}
    # No call() on Old. Any attempt to send a fallback write fails this test.
    for request in (lambda: es.Client.batch_reply(Old(), {"osc_1_wave_frame": 42}, strict=True),
                    lambda: es.Client.batch_reply(Old(), {"volume": {"db": -6}}),
                    lambda: es.Client.batch_reply(Old(), {"env_1_attack": .3}, dry_run=True),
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
    target = "port:%d@%s" % (client.port, client.hello()["instanceId"])
    session = command + ["--session", str(client.port), client.hello()["instanceId"]]
    cli = [sys.executable, "-B", str(Path(__file__).with_name("errasynth.py"))]
    address = ["--port", str(client.port), "--instance-id", client.hello()["instanceId"]]
    env = dict(os.environ, PYTHONUTF8="1")
    env.pop("ERRA_SYNTH_PORT", None)

    def invoke(cmd, expected=0, payload=None, *, environment=env):
        proc = subprocess.run(cmd, input=json.dumps(payload), encoding="utf-8", env=environment,
                              capture_output=True, timeout=15)
        assert proc.returncode == expected, (cmd, proc.stdout, proc.stderr)
        return json.loads(proc.stdout)

    with tempfile.TemporaryDirectory() as temp:
        request_path = Path(temp) / "phrase.json"
        request_path.write_text(json.dumps({"phrase": {"notes": [
            {"note": 48, "start": 0, "length": .5, "velocity": 90}]}}))
        phrase = invoke(cli + ["analyze", "--phrase", str(request_path)] + address)
        assert phrase["frames"] == int(phrase["sampleRate"] * 1.5) and "wav" not in phrase
    guide = invoke(cli + ["info"] + address)["cli"]
    assert "--strict" in guide["batch"] and "performance" in guide
    assert invoke(cli + ["performance", "start"], 2)["code"] == "BAD_ARGUMENT"
    if sys.platform == "win32":
        # Keep the live probe's Roaming card. Add a second card in a private
        # Local directory for just this invocation, with no listener on its port.
        with tempfile.TemporaryDirectory() as tmp, socket.socket() as spare:
            spare.bind(("127.0.0.1", 0))
            cards = Path(tmp) / "ErraSynth" / "instances"
            cards.mkdir(parents=True)
            (cards / "99123456.json").write_text(json.dumps(
                dict(pid=99123456, port=spare.getsockname()[1])), encoding="utf-8")
            result = invoke(cli + ["performance", "start"], 2, environment=dict(env, LOCALAPPDATA=tmp))
            assert result["code"] == "AMBIGUOUS_INSTANCE", result
        assert invoke(cli + ["performance", "start"], 2)["code"] == "BAD_ARGUMENT"
        print("PASS unpinned performance: single probe, extra inactive card, single probe")
    assert not invoke(cli + ["performance"] + address)["enabled"]
    assert invoke(cli + ["performance", "start"] + address)["enabled"]
    try:
        assert invoke(session + ["performance"])["enabled"]
    finally:
        assert not invoke(cli + ["performance", "stop"] + address)["enabled"]

    name = "osc_1_wave_frame"
    original = client.get(name)
    frame = client.readout(name)["sourceFrame"]
    assert invoke(session + ["readout", "--stdin"], payload={"name": name})["sourceFrame"] == frame
    assert invoke(cli + ["readout", name] + address)["sourceFrame"] == frame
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
    preview = cli + ["setmany", "--dry-run", "env_1_attack=3ms", "lfo_1_sync=0",
                     "lfo_1_frequency=2hz", "volume=-6db"]
    check = invoke(preview + address)
    assert check["valid"] and check["changes"]["volume"]["after"] == 5476
    assert not invoke(preview + ["filter_1_cutof=80"] + address, 3)["valid"]
    assert client.undo("info") == before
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


def check_phrase(c, status, call, reject):
    assert status["capabilities"]["phraseRender"]

    def raw_peak(result, key):
        levels = result["rawLevels"]
        peak = result["fullPeak"]
        assert levels["targetPeakDbFS"] == -2
        raw = levels[key]
        assert raw["overFullScale"] is (peak > 1)
        if peak == 0:
            assert raw["samplePeakDbFS"] is None and "suggestedCutDb" not in raw
        else:
            db = 20 * math.log10(peak)
            assert math.isclose(raw["samplePeakDbFS"], db, abs_tol=1e-5)
            if db > -2:
                assert db + 2 - 1e-5 <= raw["suggestedCutDb"] < db + 2.10001
            else:
                assert "suggestedCutDb" not in raw
        return raw

    notes = [dict(note=n, start=0, length=1, velocity=100) for n in (48, 52, 55)]
    notes.append(dict(note=48, start=1, length=.5, velocity=85))
    p = dict(units="beats", bpm=120, notes=notes, tailSeconds=.5)
    history = c.undo("info")
    controls = c.get_many(["volume", "beats_per_minute", "env_1_attack"])
    pattern = call("pattern", action="get")["data"]
    with tempfile.TemporaryDirectory() as temp:
        a = call("analyze_preset", phrase=p, keepReference=True, wavDir=temp)
        reference_peak = raw_peak(a, "reference")
        assert a["frames"] == round(1.25 * a["sampleRate"]) and a["tailFrames"] == a["sampleRate"] // 2
        assert a["bpm"] == 120 and a["lufs"] is not None and a["fullPeak"] > 0
        assert sum(x["frames"] for x in a["sections"]) == a["frames"]
        assert len(a["sections"]) == 2 and a["sections"][0]["rms"] > 0
        ref = a["referenceId"]
        for invalid in (dict(p, notes=[]), dict(p, notes=notes + notes[:1]), dict(p, bpm=0),
                        dict(p, notes=[dict(notes[0], velocity=0)]), dict(p, tailSeconds=-1),
                        dict(p, notes=[dict(notes[0], length=62)]), dict(p, units="bars"),
                        dict(p, notes=[dict(notes[0], length=0)]), dict(p, notes=notes*33)):
            reject("analyze_preset", phrase=invalid, wavDir=temp)
        for args in (dict(grid={}), dict(note=42), dict(isolated=False), dict(path="no"),
                     dict(comparePhrase="stale"), dict(comparePhrase=ref, keepReference=True)):
            reject("analyze_preset", phrase=p, wavDir=temp, **args)
        reject("analyze_preset", phrase=dict(p, bpm=100), comparePhrase=ref, wavDir=temp)
        reject("analyze_preset", phrase=dict(p, notes=[dict(notes[0], velocity=90), *notes[1:]]),
               comparePhrase=ref, wavDir=temp)
        assert len(list(Path(temp).glob("*.wav"))) == 1
        b = call("analyze_preset", phrase=p, comparePhrase=ref, wavDir=temp)
        assert b["rawLevels"]["reference"] == reference_peak
        raw_peak(b, "candidate")
        assert b["comparison"]["referenceLufs"] == a["lufs"]
        assert abs(b["comparison"]["matchedDeltaLU"]) <= .2
        assert b["comparison"]["gainDbA"] <= 0 and b["comparison"]["gainDbB"] <= 0
        for file in (a["wav"], b["wav"], b["matchedA"], b["matchedB"]):
            assert Path(file).stat().st_size >= a["frames"] * 4
        short = dict(notes=[dict(notes[0], length=.15)], tailSeconds=0)
        tiny = call("analyze_preset", phrase=short, keepReference=True)
        short_peak = raw_peak(tiny, "reference")
        assert tiny["lufs"] is None and tiny["matchUnavailable"]
        reject("analyze_preset", phrase=p, comparePhrase=ref)
        unsuitable = call("analyze_preset", phrase=short, comparePhrase=tiny["referenceId"])
        assert "comparison" not in unsuitable and unsuitable["matchUnavailable"]
        assert unsuitable["rawLevels"]["reference"] == short_peak
        raw_peak(unsuitable, "candidate")
        raw_peak(call("analyze_preset", phrase=short), "render")
    print("PASS pre-match peak levels via MCP, including short phrases without a loudness match")
    assert c.undo("info") == history and c.get_many(list(controls)) == controls
    assert call("pattern", action="get")["data"] == pattern
    print("PASS isolated phrase chords, retrigger, beat timing, tail, mismatches, short clips, A/B files and intact history")


def check_physical_units(c, status, call, reject):
    assert status["capabilities"]["parameterPreview"] and status["capabilities"]["physicalUnits"]
    values = {"env_1_attack": {"ms": 3}, "env_1_release": {"s": .25},
              "lfo_1_frequency": {"hz": 2}, "lfo_1_sync": 0,
              "filter_1_cutoff": {"hz": 900}, "volume": {"db": -12}}
    before = c.get_many(list(values))
    history = c.undo("info")
    def check_preview(payload, valid):
        r = call("set_parameters", dryRun=True, values=payload)
        assert r["valid"] is valid and r["dryRun"] and r["applied"] == {}, r
        assert c.get_many(list(values)) == before and c.undo("info") == history
        return r
    plan = check_preview(values, True)
    assert math.isclose(plan["changes"]["env_1_attack"]["afterPhysical"]["ms"], 3, rel_tol=1e-5)
    assert plan["changes"]["volume"]["after"] == 68**2
    for bad in ({"volume": {"db": -81}}, {"volume": {"db": 8}}, {"env_1_attack": {"ms": -1}},
                {"env_1_attack": {"ms": 3, "s": .003}}, {"env_1_release": {"hz": 3}},
                {"lfo_1_sync": 1}, {"lfo_1_frequency": {"hz": 0}},
                {"filter_1_cutof": 50}, {"filter_1_cutoff": {"hz": 25000}},
                {"lfo_1_sync": "not-a-mode"}, {"lfo_1_sync": 1.5}):
        invalid = {**values, **bad}
        assert check_preview(invalid, False)["errors"]
        reject("set_parameters", values=invalid)
        assert c.get_many(list(values)) == before and c.undo("info") == history
    reject("set_parameters", dryRun="false", values=values)
    reject("set_parameters", dry_run=True, values=values)
    assert c.get_many(list(values)) == before and c.undo("info") == history
    written = call("set_parameters", values=values)
    assert written == {k: v["after"] for k, v in plan["changes"].items()}
    for k, unit, target_value in (("env_1_attack", "ms", 3), ("env_1_release", "ms", 250),
                                  ("lfo_1_frequency", "hz", 2), ("volume", "db", -12),
                                  ("filter_1_cutoff", "hz", 900)):
        r = call("get_parameter", name=k)
        assert math.isclose(r["physical"][unit], target_value, rel_tol=1e-5), r
        assert r["value"] == written[k]
        if k == "lfo_1_frequency":
            assert r["freeRateActive"]
    assert call("undo", action="undo")["changed"] and c.get_many(list(values)) == before
    check = call("get_parameter", name="lfo_1_tempo")
    assert check["currentLabel"] == check["labels"][int(check["value"])]
    print("PASS unit preview, rejected mixed batches, Hz sync guard, physical round trips and grouped undo")


def test(probe, server, query, command):
    port = int(probe.stdout.readline().strip().split()[-1])
    c = es.Client(port)
    assert c.hello()["pid"] == probe.pid
    target = "port:%d@%s" % (port, c.hello()["instanceId"])
    assert c.hello()["pluginKind"] == "instrument" and c.hello()["capabilities"]["oscillators"]
    chain = c.readout("effect_chain_order")["effectChain"]
    assert len(set(chain["order"])) == len(chain["order"]) == 10
    switches = c.get_many([name + "_on" for name in chain["order"]])
    assert chain["enabled"] == [name for name in chain["order"] if switches[name + "_on"]]
    def rpc(method, **params):
        server.stdin.write(json.dumps(dict(jsonrpc="2.0", id=1, method=method, params=params)) + "\n")
        server.stdin.flush()
        return json.loads(server.stdout.readline())["result"]

    def call(tool_name, **args):
        result = rpc("tools/call", name=tool_name, arguments=dict(instance=target, **args))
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
    expected = set(mcp.SOUND_TOOLS) - {"listen"}
    packaged = Path(command[0]).name.lower() == "errasynthbridge.exe"
    if (Path(command[0]).with_name("ErraDraft.exe").is_file() if packaged else mcp.draft.worker_path()):
        expected.add("draft_preset")
    assert tools == expected, tools ^ expected
    assert "readout" in tools
    assert call("readout", name="osc_1_wave_frame")["sourceFrame"]["mode"] == "single"
    assert "unisonVoices" in call("readout", name="osc_1_unison_voices")
    assert "chorusPairs" in call("readout", name="chorus_voices")
    status = call("get_status")
    assert status["target"] == "port:%d" % port and status["guide"]["tableReadback"]
    assert "design" not in status and "preflight" not in status
    undo_before = c.undo("info")
    check = call("get_status", preflight=True)["preflight"]
    assert not check["missing"], check
    assert check["sampleZones"] == c.sample("zones")["count"]
    assert check["nonDefaultCount"] == sum(r["value"] != r["default"] for r in c.schema())
    assert check == call("get_status", design=True)["preflight"]
    assert c.undo("info") == undo_before and status["oscillators"] == c.oscillator_status()
    print("PASS read-only preflight", check)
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
    if status["capabilities"].get("noteGrid"):
        for bad in ({"notes": []}, {"notes": [60, 60]}, {"notes": [False]}, {"notes": [128]},
                    {"velocitiesMidi": [0]}, {"velocitiesMidi": [80, 40]}, {"velocitiesMidi": [1, 2, 3, 4]}):
            reject("analyze_preset", grid=bad)
            assert c.raw(dict(cmd="analyzeIsolated", grid=dict({"notes": [60], "velocitiesMidi": [80]}, **bad))).get("code") == "BAD_ARGUMENT"
        for bad in (dict(note=60), dict(isolated=False), dict(path="never-import"), dict(compareTo=isolated),
                    dict(repeats=3), dict(seconds=6), dict(velocity=.8)):
            reject("analyze_preset", grid={}, **bad)
        history = c.undo("info")
        sweep = call("analyze_preset", grid={}, seconds=.25)
        assert [(r["note"], r["velocityMidi"]) for r in sweep["renders"]] == [
            (n, v) for n in (36, 48, 60, 72, 84) for v in (40, 80, 120)]
        assert sweep["renderer"] == "isolated" and not sweep["includesUserRack"]
        assert not sweep["summary"]["nearSilent"] and len(sweep["summary"]["byVelocity"]) == 3
        assert c.undo("info") == history and c.oscillator_status() == before
        print("PASS 15 isolated notes, grid ordering, bounds and read-only history")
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
        if status["capabilities"].get("noteGrid"):
            silence = call("analyze_preset", grid=dict(notes=[45, 69], velocitiesMidi=[64]), seconds=.25)
            quiet_phrase = call("analyze_preset", phrase=dict(notes=[dict(note=60, velocity=100, start=0, length=.5)]))
            assert quiet_phrase["lufs"] is None and quiet_phrase["matchUnavailable"]
            assert quiet_phrase["fullPeak"] < 1e-5
            assert silence["summary"]["nearSilent"] == [[45, 64], [69, 64]]
            assert silence["summary"]["byVelocity"][0]["spreadDb"] is None
            muted = call("wavetable", action="audition", oscillator=1, seconds=.05,
                         candidates=[dict(harmonics=[1])])
            assert muted["warmupDiscarded"] and all(r["fullPeak"] < 1e-5 for r in muted["renders"])
            cold = call("analyze_preset", isolated=True, seconds=.05)
            assert not cold["engineReused"] and cold["fullPeak"] < 1e-5
            print("PASS silent grid, muted 50 ms audition and cold single note after warmup")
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
    check_phrase(c, status, call, reject)
    check_physical_units(c, status, call, reject)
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
    if status["capabilities"].get("waveAudition"):
        options = dict(action="audition", oscillator=1, seconds=0.5, note=60, velocity=0.8)
        recipes = [dict(harmonics=[1]), dict(harmonics=[1, 0.6], endHarmonics=[1, 0, 0.8], frames=8)]
        for bad in ([], recipes * 2, [{"harmonics": [0]}], [{"harmonics": [1], "typo": 1}]):
            reject("wavetable", **options, candidates=bad)
        time.sleep(.4)
        history = c.undo("info")
        with tempfile.TemporaryDirectory() as tmp:
            batch = call("wavetable", **options, candidates=recipes, wavDir=tmp)
            assert not batch["applied"] and not batch["includesUserRack"]
            assert [r["index"] for r in batch["renders"]] == [0, 1, 2]
            for render in batch["renders"]:
                path = Path(render["wav"])
                data = path.read_bytes()
                assert path.parent == Path(tmp) and data[:4] == b"RIFF" and data[8:12] == b"WAVE"
                fmt = data.index(b"fmt ") + 8
                assert int.from_bytes(data[fmt+4:fmt+8], "little") == 48000
                assert int.from_bytes(data[fmt+14:fmt+16], "little") == 32
                start = data.index(b"data", fmt) + 8
                assert len(data[start:]) == 24000 * 2 * 4
                assert render["fullRms"] > 0
            assert len(set(r["wav"] for r in batch["renders"])) == 3
            assert abs(batch["renders"][1]["centroidHz"] - 261.63) < 12
            if status["capabilities"].get("noteGrid"):
                grid = call("analyze_preset", grid=dict(notes=[57], velocitiesMidi=[1, 127]),
                            raw=True, seconds=.5, wavDir=tmp)
                assert len(grid["renders"]) == 2 and grid["renders"][1]["velocity"] == 1
                assert all(r["samples"] == 24000 and Path(r["wav"]).is_file() for r in grid["renders"])
                assert len(list(Path(tmp).glob("*.wav"))) == 5
                print("PASS grid raw metrics and WAV files alongside audition")
        assert call("wavetable")["oscillators"] == before and history == c.undo("info")
        pick = dict(action="apply", oscillator=1, auditionId=batch["auditionId"], index=2)
        for change in (dict(index=0), dict(index=3), dict(oscillator=2), dict(auditionId="other")):
            reject("wavetable", **dict(pick, **change))
        applied = call("wavetable", **pick)
        assert applied["applied"] and applied["keyframes"] == 8 and applied["renderChanged"]
        assert applied["renderedFrames"] == applied["readback"]["frames"] == 256
        reject("wavetable", **pick)
        time.sleep(.4)
        assert call("undo", action="undo")["changed"] and call("wavetable")["oscillators"] == before
        assert call("undo", action="redo")["changed"]
        assert call("wavetable")["oscillators"][0] == applied["readback"]
        assert call("undo", action="undo")["changed"]
        pick["auditionId"] = call("wavetable", **options, candidates=recipes)["auditionId"]
        call("set_parameters", strict=True, values={"osc_1_wave_frame": alternate})
        reject("wavetable", **pick)
        assert c.get("osc_1_wave_frame") == alternate
        assert call("undo", action="undo")["changed"]
        assert call("wavetable")["oscillators"] == before
        pick["auditionId"] = call("wavetable", **options, candidates=recipes)["auditionId"]
        print("PASS isolated multi-candidate float WAVs, one undo/redo, instance ticket and parameter guard")
    generated = call("wavetable", action="generate", oscillator=1, harmonics=[1],
                     endHarmonics=[1, 0.7, 0.45, 0.35], frames=16)
    if status["capabilities"].get("waveAudition"):
        reject("wavetable", **pick)
        print("PASS changed wave source blocks stale audition")
    assert generated["renderChanged"] and generated["keyframes"] == 16
    assert generated["renderedFrames"] == generated["readback"]["frames"] == 256
    edited = call("get_status", preflight=True)
    assert edited["oscillators"][0]["renderId"] == generated["readback"]["renderId"]
    assert edited["preflight"]["factoryInit"] == "unknown"
    assert edited["preflight"]["action"] == "preserveBeforeReplacing"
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
    assert status["capabilities"]["waveRecipe"]
    keys = base["positions"]
    last = frame(keys[-1])
    region = dict(endPosition=keys[-1], steps=[{"op": "reverse"}, {"op": "sortBrightness"},
                                             {"op": "scale", "band": "even", "gain": 1, "endGain": .1}])
    time.sleep(.35)
    cursor = c.undo("info")
    for bad in (dict(region, endPosition=128), dict(region, steps=[]),
                dict(region, steps=[{"op": "scale", "firstBin": 1, "gain": .1}]),
                dict(region, steps=[{"op": "reverse", "gain": 1}]),
                dict(region, steps=[{"op": "unknown"}]), dict(region, steps=[{"op": "reverse"}]*9)):
        reject("wave_frame", oscillator=1, position=0, op="set", revision=rev, recipe=bad)
    reject("wave_frame", oscillator=1, position=0, op="set", revision=rev, recipe=region, morph="hold")
    reject("wave_frame", oscillator=1, position=0, op="preview", recipe=region)
    reverse = frame(0, "preview", recipe=dict(region, steps=[{"op": "reverse"}]), revision=rev)
    assert [k["fromPosition"] for k in reverse["keys"]] == keys[::-1]
    trial = frame(0, "preview", recipe=region, revision=rev)
    assert trial["changedKeys"] and not trial["applied"] and frame(0)["revision"] == rev
    assert c.undo("info") == cursor
    applied = frame(0, "set", recipe=region, revision=rev)
    assert applied["applied"] and trial["keys"] == applied["keys"]
    end = frame(keys[-1])
    def amp(r, i):
        return r["spectrum"][i-1]["amplitude"]
    for harmonic, gain in ((1, 1), (2, .1), (3, 1)):
        assert math.isclose(amp(end, harmonic), amp(last, harmonic)*gain, abs_tol=1e-5)
    reject("wave_frame", oscillator=1, position=0, op="set", recipe=region, revision=rev)
    assert call("undo", action="undo")["changed"] and frame(0)["revision"] == rev
    assert call("undo", action="redo")["changed"] and frame(0)["revision"] == applied["revision"]
    assert call("undo", action="undo")["changed"] and frame(0)["revision"] == rev
    print("PASS multi-key recipe validation, preview isolation, ordering, harmonic ramp, revision and grouped undo")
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
    assert "renderedFrames" not in preview
    assert written["renderedFrames"] == mid["renderedFrames"] == base["renderedFrames"] == 256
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

        def current_patch():
            return (c.hello()["preset"], c.schema(), c.oscillator_status(), c.mod_list(), c.undo("info"))

        baseline = current_patch()
        fx = json.loads(original_bytes)
        settings = fx["settings"]
        for key in list(settings):
            if key.startswith(("osc_", "sample_")) or key in ("wavetables", "sample"):
                del settings[key]
        settings["delay_on"] = 1 - settings["delay_on"]
        for ext in ("vital", "errasynth"):
            if ext == "errasynth":
                fx["erra_plugin_kind"] = "effect"
            file = Path(tmp) / ("fx-only." + ext)
            file.write_text(json.dumps(fx), encoding="utf-8")
            refusal = rpc("tools/call", name="import_preset", arguments=dict(instance=target, path=str(file)))
            assert refusal.get("isError") and "ErraSynth FX" in refusal["content"][0]["text"], refusal
            assert current_patch() == baseline
        print("PASS FX-only import refusal preserves instrument controls, tables, routes and undo")

        # The loader reads author metadata after controls, routes, sample and
        # tables. Exercise recovery after writes as well as early rejection.
        for case in ("missing-sample", "short-pcm", "bad-byte", "bad-padding", "short-lfo", "missing-wave", "missing-route", "late-author"):
            bad = json.loads(original_bytes)
            settings = bad["settings"]
            settings["delay_on"] = 1 - settings["delay_on"]
            if case == "missing-sample":
                del settings["sample"]
            elif case == "short-pcm":
                settings["sample"]["samples"] = settings["sample"]["samples"][:-8]
            elif case in ("bad-byte", "bad-padding"):
                pcm = settings["sample"]["samples"]
                settings["sample"]["samples"] = ("!" if case == "bad-byte" else "=") + pcm[1:]
            elif case == "short-lfo":
                settings["lfos"][-1]["points"] = []
            elif case == "missing-wave":
                settings["wavetables"][-1]["groups"] = []
            elif case == "missing-route":
                settings["modulations"].pop()
            else:
                bad["author"] = {}
                settings["sample"]["name"] = "should not survive"
                settings["wavetables"][0]["name"] = "should not survive"
                settings["lfos"][0]["points"][1] = 0.375
            broken = Path(tmp) / (case + ".errasynth")
            broken.write_text(json.dumps(bad), encoding="utf-8")
            refusal = rpc("tools/call", name="import_preset", arguments=dict(instance=target, path=str(broken)))
            assert refusal.get("isError"), case
            if case == "late-author":
                assert "Previous patch restored" in refusal["content"][0]["text"], refusal
            assert current_patch() == baseline, case
            recovered = Path(tmp) / (case + "-recovered.errasynth")
            c.save_preset(str(recovered), snapshot=True)
            assert json.loads(recovered.read_bytes()) == json.loads(original_bytes), case
        print("PASS incomplete preset rejection and rollback after late metadata error")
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
    curve_tracking = status["capabilities"].get("lfoShapes")
    if curve_tracking:
        curve_ref = call("analyze_preset", isolated=True, repeats=3, seconds=.3, trackChanges=True)
        shapes = curve_ref["patchState"]["lfoShapes"]
        assert len(shapes) == 8
        unchanged = call("analyze_preset", compareTo=curve_ref)
        assert unchanged["comparison"]["changes"]["lfoShapes"] == {}
        legacy_ref = json.loads(json.dumps(curve_ref))
        del legacy_ref["patchState"]["lfoShapes"]
        legacy_ref["reportId"] = mcp.feedback.report_id(legacy_ref)
        assert call("analyze_preset", compareTo=legacy_ref)["comparison"]["changes"]["lfoShapes"] is None
        partial = json.loads(json.dumps(curve_ref))
        del partial["patchState"]["lfoShapes"]["lfo_8"]
        partial["reportId"] = mcp.feedback.report_id(partial)
        reject("analyze_preset", compareTo=partial)
        print("PASS unchanged LFOs, older baseline and incomplete report refusal")
        for n in range(1, 9):
            single = call("lfo_shape", lfo=n)
            assert shapes[f"lfo_{n}"] == {key: single[key] for key in ("points", "smooth")}
    else:
        assert quiet["comparison"]["changes"]["lfoShapes"] is None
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
    if curve_tracking:
        changes = call("analyze_preset", compareTo=curve_ref)["comparison"]["changes"]
        assert set(changes["lfoShapes"]) == {"lfo_2"}, changes
        delta = changes["lfoShapes"]["lfo_2"]
        assert delta["before"]["points"] == original["points"] and delta["after"]["points"] == actual["points"]
        assert delta["targetsBefore"] == delta["targetsAfter"] == []
        assert not changes["routesBySlot"]
        print("PASS full precision LFO snapshot, unrouted curve and redo")
    print("PASS LFO bounds, preview isolation, axis, readback, undo and redo")
    if query:
        matches = call("wavetable", action="search", query=query)
        assert matches["tables"], "choose an existing multi-frame wavetable with --query"
        args = dict(action="load", oscillator=1, path=matches["tables"][0])
        first = call("wavetable", **args)
        assert first["renderChanged"] and first["readback"]["frames"] > 1
        assert first["renderedFrames"] == first["readback"]["frames"]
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
        assert "routes" in state["preflight"]["observed"]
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
        if curve_tracking:
            a = call("analyze_preset", isolated=True, repeats=3, seconds=.3, trackChanges=True)
            call("lfo_shape", op="set", lfo=1, points=curve, smooth=True)
            b = call("analyze_preset", compareTo=a)
            changes = b["comparison"]["changes"]
            assert set(changes["lfoShapes"]) == {"lfo_1"}
            delta = changes["lfoShapes"]["lfo_1"]
            assert delta["targetsBefore"] == delta["targetsAfter"] == ["filter_1_cutoff", "osc_1_wave_frame"]
            assert delta["after"]["smooth"] is True
            call("lfo_shape", op="set", lfo=1, points=curve, smooth=False)
            d = call("analyze_preset", compareTo=b)["comparison"]["changes"]["lfoShapes"]["lfo_1"]
            assert d["before"]["points"] == d["after"]["points"] and not d["after"]["smooth"]
            print("PASS shared LFO destinations and smoothing-only change")
        name = "osc_1_wave_frame"
        c.mod_set("lfo_1", name, bypass=True)
        try:
            observed = call("get_status", design=True)["design"]
            row = next(item for item in observed["frameChecks"] if item["parameter"] == name)
            assert "allFrameRoutesBypassed" in row["issues"]
            assert "filter_1_cutoff" in observed["sharedSources"]["lfo_1"]
            assert c.readout(name)["sourceFrame"]["frames"] == row["lastFrame"] + 1
        finally:
            c.mod_set("lfo_1", name, bypass=False)
        assert not any("allFrameRoutesBypassed" in item["issues"]
                       for item in call("get_status", design=True)["design"]["frameChecks"]
                       if item["parameter"] == name)
        report = call("readout", name=name, windowMs=150)
        assert report["frameWindow"]["frameSamples"] >= 2
        assert "frameWindow" not in call("readout", name=name)
        print("PASS independent frame-route bypass with shared LFO and optional readout window")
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


    assert status["capabilities"]["routeTrial"]
    call("set_parameters", strict=True, values={"distortion_on": 1, "distortion_mix": .1})
    for dest, depth in [("distortion_mix", .75), ("osc_1_wave_frame", .3)]:
        call("connect_modulation", source="lfo_7", destination=dest, amount=depth)
    time.sleep(.4)
    connections = call("get_status", design=True)["design"]["connections"]
    slot = next(r["slot"] for r in connections if r["source"] == "lfo_7" and r["destination"] == "distortion_mix")
    option = dict(slot=slot, source="lfo_7", destination="distortion_mix", fromAmount=.75, amount=.15)
    phrase = dict(notes=[dict(note=36, velocity=100, start=.1, length=.55)], tailSeconds=.25)
    original = call("analyze_preset", phrase=phrase, keepReference=True)
    cursor = c.undo("info")
    for bad in (dict(option, slot=0), dict(option, destination="delay_dry_wet"),
                dict(option, fromAmount=.5), dict(option, amount=1.1), dict(option, source="lfo_8")):
        reject("analyze_preset", phrase=phrase, routeTrial=bad)
    reject("analyze_preset", phrase=phrase, routeTrial=option, keepReference=True)
    reject("analyze_preset", routeTrial=option)
    with tempfile.TemporaryDirectory() as tmp:
        trial = call("analyze_preset", phrase=phrase, routeTrial=option, wavDir=tmp)
        assert not trial["routeTrial"]["applied"]
        assert "osc_1_wave_frame" in trial["routeTrial"]["sharedDestinations"]
        assert all(Path(trial[k]).is_file() for k in ("referenceWav", "wav", "matchedA", "matchedB"))
    assert status["capabilities"]["patchTrial"]
    current = c.get_many(["distortion_mix", "distortion_drive"])
    mix = {"name": "distortion_mix", "from": current["distortion_mix"], "value": .28}
    drive = {"name": "distortion_drive", "from": current["distortion_drive"], "value": 7}
    combo = dict(parameters=[mix, drive], routes=[option])
    for bad in ({}, {"parameters": []}, {"parameters": [mix, mix]}, {"routes": [option, option]},
                dict(combo, invalid=True), {"routes": [dict(option, fromAmount=.25)]},
                {"routes": [dict(option, destination="osc_1_wave_frame")]},
                {"parameters": [dict(mix, value=1.5)]}, {"parameters": [dict(mix, value=False)]},
                {"parameters": [dict(mix, name="distortion_on", **{"from": 1, "value": 0})]},
                {"parameters": [dict(mix, name="oversampling")]},
                {"parameters": [dict(mix, name=f"modulation_{slot}_amount", **{"from": .75})]},
                {"parameters": [dict(mix, **{"from": .8}), drive], "routes": [option]},
                {"parameters": [mix] * 9}, {"routes": [option] * 5}):
        reject("analyze_preset", phrase=phrase, patchTrial=bad)
    for extra in (dict(routeTrial=option), dict(keepReference=True), dict(comparePhrase=original["referenceId"])):
        reject("analyze_preset", phrase=phrase, patchTrial=combo, **extra)
    reject("analyze_preset", patchTrial=combo)
    with tempfile.TemporaryDirectory() as tmp:
        result = call("analyze_preset", phrase=phrase, patchTrial=combo, wavDir=tmp)
        report = result["patchTrial"]
        assert report["applied"] is False and report["parameters"] == combo["parameters"]
        assert report["routes"] == [option] and "osc_1_wave_frame" in report["sharedBySlot"][str(slot)]
        assert len(report["referenceSections"]) == len(result["sections"]) > 0
        assert report["referenceEndPeak"] <= report["referencePeak"]
        assert report["referenceTailPeak"] <= report["referencePeak"]
        assert all(Path(result[k]).is_file() for k in ("referenceWav", "wav", "matchedA", "matchedB"))
        assert abs(result["comparison"]["matchedDeltaLU"]) < .2
    for partial in (dict(parameters=[drive]), dict(routes=[option])):
        assert call("analyze_preset", phrase=phrase, patchTrial=partial)["patchTrial"]["applied"] is False
    assert c.get_many(list(current)) == current
    assert c.undo("info") == cursor
    assert call("get_status", design=True)["design"]["connections"] == connections
    assert status["capabilities"]["offerPatch"]
    reject("analyze_preset", phrase=phrase, offerPatch=True)
    reject("analyze_preset", phrase=phrase, patchTrial=combo, offerPatch=1)
    offered = call("analyze_preset", phrase=phrase, patchTrial=combo, offerPatch=True)
    assert offered["review"]["state"] == "pending" and offered["review"]["id"]
    reject("analyze_preset", phrase=phrase, patchTrial=combo, offerPatch=True)
    assert c.get_many(list(current)) == current and c.undo("info") == cursor
    print("PASS pending comparison without live writes, duplicate refused")
    check_a = call("analyze_preset", phrase=phrase, comparePhrase=original["referenceId"])
    assert check_a["comparison"]["referenceLufs"] == original["lufs"]
    c.mod_set("lfo_7", "distortion_mix", bypass=True)
    reject("analyze_preset", phrase=phrase, routeTrial=option)
    reject("analyze_preset", phrase=phrase, patchTrial=combo)
    print("PASS linked patchTrial, independent controls and routes, guards, matched files and preserved state")
    print("PASS FX route trial: source, destination, bypass and depth guards, shared LFO and previous A unchanged")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe", help="path to the ErraAgentProbe executable")
    parser.add_argument("--query", help="optional distinctive multi-frame table name")
    parser.add_argument("--bridge", help="test the packaged Windows server instead of the source script")
    args = parser.parse_args()
    grid_cases()
    preflight_cases()
    frame_check_cases()
    frame_window_cases()
    legacy()
    registration_cases()
    shared_pid_cases()
    identity_cases()
    effect_cases()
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
