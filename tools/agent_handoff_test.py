"""Exercise the AI-page prompt against a disposable probe and packaged Bridge."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
import uuid

import errasynth_client as es


def test(probe):
    bridge = probe.parent / "AgentBridge" / "ErraSynthBridge.exe"
    assert bridge.is_file(), "stage AgentBridge beside the disposable ErraAgentProbe.exe"
    env = dict(os.environ, PATH=str(Path(os.environ["SystemRoot"]) / "System32"),
               PYTHONUTF8="1", ERRASYNTH_HEARING="1")
    second = replacement = None
    proc = subprocess.Popen([probe, "--handoff"], stdout=subprocess.PIPE,
                            text=True, encoding="utf-8", env=env)
    try:
        prompt = json.loads(proc.stdout.readline())
        assert "pluginKind" in prompt and "effectChain" in prompt
        match = re.search(r"^& '((?:''|[^'])+)' --session (\d+) ([0-9a-f]{32})$", prompt, re.M)
        assert match and Path(match[1].replace("''", "'")) == bridge
        port, identity = match[2], match[3]
        assert proc.stdout.readline().strip() == "PORT " + port
        assert es.token_for_port(int(port)) and es.token_for_port(int(port)) not in prompt
        prefix = [bridge, "--session", port, identity]

        def run(*options, data=None, fail=False, cmd=prefix):
            args = [*cmd, *options]
            if data is not None:
                args.append("--stdin")
            result = subprocess.run(args, input=json.dumps(data, ensure_ascii=False) if data is not None else "",
                                    text=True, encoding="utf-8", capture_output=True, timeout=20, env=env)
            assert result.returncode == (2 if fail else 0), (result.stdout[:300], result.stderr[:300])
            return json.loads(result.stdout)

        start = run()
        assert run("--version", cmd=[bridge])["bridgeVersion"] == start["bridgeVersion"]
        assert start["connected"] and start["instanceId"] == identity and "listen" not in start["tools"]
        assert "wave_frame" in run("--guide", "frames")["guide"]
        assert "design.sharedSources" in run("--guide", "design")["guide"]
        assert "design" in run("--describe", "get_status")["inputSchema"]["properties"]
        assert "design" in start["patch"]["shortcuts"]
        assert start["patch"]["pluginKind"] == "instrument"
        assert len(run("readout", data={"name": "effect_chain_order"})["effectChain"]["order"]) == 10
        detail = run("get_status", data={"design": True})
        assert detail["routes"] == len(detail["design"]["connections"])
        assert len(detail["design"]["signalPath"]["destinations"]) == 3
        assert run("get_status", data={"design": "false"}, fail=True)["code"] == "BAD_ARGUMENT"
        print("PASS session design guide, schema, routing and boolean validation")
        assert run("--describe", "wavetable")["name"] == "wavetable"
        help_info = run("--help")
        assert "Pad" in help_info["styles"] and "exit code 0" in help_info["usage"]
        assert help_info["bridgeVersion"] == start["bridgeVersion"] and help_info["version"] == start["version"]
        assert "readout" in start["tools"]
        observation = run("readout", data={"name": "osc_1_wave_frame", "windowMs": 150})
        assert observation["frameWindow"]["frameSamples"] >= 2
        assert "frameWindow" not in run("readout", data={"name": "osc_1_wave_frame"})
        run("readout", data={"name": "effect_chain_order", "windowMs": 150}, fail=True)
        readout = run("readout", data=help_info["read"]["readout"])
        assert readout["sourceFrame"]["mode"] == "single" and readout["sourceFrame"]["frames"] == 1
        print("PASS session readout detects the initial single-frame table")
        examples = help_info["examples"]
        assert run(examples["preflight"]["tool"], data=examples["preflight"]["stdin"])["preflight"] == detail["preflight"]
        if start["patch"]["capabilities"].get("waveAudition"):
            assert not run(examples["audition"]["tool"], data=examples["audition"]["stdin"])["applied"]
        if start["patch"]["capabilities"].get("noteGrid"):
            assert len(run(examples["keyboard"]["tool"], data=examples["keyboard"]["stdin"])["renders"]) == 15
        if start["patch"]["capabilities"].get("phraseRender"):
            example = examples["phrase"]
            a = run(example["tool"], data=dict(example["stdin"], keepReference=True))
            b = run(example["tool"], data=dict(example["stdin"], comparePhrase=a["referenceId"]))
            assert b["frames"] == a["frames"] and "comparison" in b
            print("PASS phrase help and cross-process A/B reference")
        print("PASS executable read-only help examples for this engine")
        assert "without an ok" in run("--describe", "set_parameters")["description"]
        assert run("set_parameters", data={"strict": True, "values": {"osc_1_wave_frame": 0}}) == {"osc_1_wave_frame": 0}
        if start["patch"]["capabilities"].get("parameterPreview"):
            plan = run("set_parameters", data={"dryRun": True, "values": {"volume": {"db": -12}}})
            assert plan["valid"] and not plan["applied"] and plan["changes"]["volume"]["after"] == 4624
        assert "Pad" in run("--describe", "save_preset")["inputSchema"]["properties"]["style"]["enum"]
        for typo, expected in (("listen", "analyze_preset"), ("set_parameter", "set_parameters"),
                               ("render_preset", "analyze_preset"), ("list_modulations", "list_modulation_connections")):
            assert expected in run("--describe", typo, fail=True)["error"]
        groups = run("list_parameters", data={"prefixes": ["osc_1_", "osc_1_wave_", "env_1_"], "names_only": True})
        assert "osc_1_wave_frame" in groups and "env_1_attack" in groups and len(groups) == len(set(groups))
        run("list_parameters", data={"prefixes": [""]}, fail=True)
        print("PASS session help, style enum, tool suggestions and merged parameter groups")
        print("PASS AI page to packaged Bridge, pinned identity and on-demand help")
        status = run("get_status")
        before = status["oscillators"]
        assert start["patch"]["oscillators"] == before
        assert start["patch"]["capabilities"]["strictBatch"] and "batch" in status["guide"]
        first = run("--discover", cmd=[bridge])
        if first["count"] == 1:
            assert first["state"] == "ready" and first["patch"]["oscillators"] == before
            assert first["instances"][0]["sessionArgs"] == prefix[1:]
        print("PASS first-call patch matches full status")
        assert start["patch"]["capabilities"]["frameBlend"]
        assert run("--describe", "wave_frame")["inputSchema"]["properties"]["position"]["maximum"] == 256
        assert "PLAY POS" in run("--guide", "frames")["guide"]
        key = "osc_1_frame_blend"
        assert before[0]["controls"][key] == 0
        for value in (1, 0):
            run("set_parameters", data={"strict": True, "values": {key: value}})
            observed = run("get_status")["oscillators"]
            assert observed[0]["controls"][key] == value and observed[1:] == before[1:]
            checks = run("get_status", data={"design": True})["design"]["frameChecks"]
            expected = [dict(parameter="osc_1_wave_frame", lastFrame=0, issues=["singleFrame"])]
            assert checks == (expected if value else []), checks
        print("PASS packaged Frame Blend discovery, readback and oscillator isolation")
        # A stale registration on the first port must never become newer
        # than its owner when a sibling starts and sweeps old records.
        stale = Path(es.instance_dir()) / ("test-" + uuid.uuid4().hex + ".json")
        with stale.open("x", encoding="utf-8") as f:
            json.dump({"port": int(port), "pid": 0}, f)
        try:
            old = time.time() - 3600
            os.utime(stale, (old, old))
            stamp = stale.stat().st_mtime_ns
            second = subprocess.Popen([probe], stdout=subprocess.PIPE, text=True, env=env)
            second_port = int(second.stdout.readline().split()[-1])
            time.sleep(.4)
            assert stale.exists() and stale.stat().st_mtime_ns == stamp, "sibling refreshed stale registration"
            print("PASS stale peer registration does not mask live instance")
        finally:
            stale.unlink(missing_ok=True)
        assert second_port != int(port)
        # PORT is printed before the probe enters its dispatch loop.
        with es.Client(second_port) as ready:
            assert ready.hello()["pid"] == second.pid
        found = subprocess.run([bridge, "--discover"], capture_output=True, text=True,
                               encoding="utf-8", env=env, timeout=15, check=True)
        response = json.loads(found.stdout)
        assert response["state"] == "choose" and "patch" not in response, (response["state"], response["count"])
        instances = response["instances"]
        assert {int(port), second_port} <= {i["port"] for i in instances}
        assert any(i["port"] == int(port) and i["instanceId"] == identity for i in instances)
        card = next(i for i in instances if i["port"] == int(port))
        for cap in ("waveAudition", "noteGrid", "saveSnapshot"):
            assert card["capabilities"][cap] == start["patch"]["capabilities"][cap]
        assert all("token" not in i for i in instances)
        with es.Client(second_port) as sibling:
            sibling_before = sibling.oscillator_status()
            assert sibling.hello()["instanceId"] != identity
        assert not run("performance")["enabled"]
        run("--monitor", "0", fail=True)
        run("performance", data={"action": "start"})
        assert run("--monitor", "1", fail=True)["code"] == "MONITOR_BUSY"
        with es.Client(second_port) as sibling:
            assert not sibling.call(cmd="performance")["enabled"]
        assert run("performance", data={"action": "stop"})["blocks"] > 0
        timed = run("--monitor", "1")
        assert timed["blocks"] > 0 and not timed["enabled"] and timed["blockSize"] == 256
        assert run("performance")["blocks"] == timed["blocks"]
        print("PASS timed monitor, ownership, frozen report and per-instance isolation")
        patch = dict(action="generate", oscillator=1, harmonics=[1], endHarmonics=[1, .6, .3], frames=12)
        stale = prefix[:-1] + ["0" * 32]
        assert run("wavetable", cmd=stale, data=patch, fail=True)["code"] == "STALE_INSTANCE"
        run("wavetable", data=dict(patch, instance="port:1"), fail=True)
        run("listen", data={}, fail=True)
        run("wavetable", data=[], fail=True)
        with es.Client(int(port)) as wrong:
            wrong.expected_instance_id = stale[-1]
            try:
                wrong.hello()
            except es.ErraSynthError as e:
                assert "instance changed" in str(e)
            else:
                raise AssertionError("server accepted stale instance")
        assert run("get_status")["oscillators"] == before
        print("PASS stale handoff, alternate target and capture refused without mutation")
        baseline = run("analyze_preset", data=dict(isolated=True, repeats=3, seconds=.6, trackChanges=True))
        created = run("wavetable", data=patch)
        assert created["renderChanged"] and created["keyframes"] == 12
        assert created["renderedFrames"] == created["readback"]["frames"] == 256
        run("connect_modulation", data=dict(source="lfo_1", destination="osc_1_wave_frame", amount=.2))
        measured = run("analyze_preset", data=dict(compareTo=baseline, directions={"centroidHz": "higher"}))
        delta = measured["comparison"]["changes"]
        assert set(delta["wavetables"]) == {"1"}
        assert delta["wavetables"]["1"]["before"]["renderId"] == before[0]["renderId"]
        assert any(not item["before"] and item["after"]["source"] == "lfo_1"
                   for item in delta["routesBySlot"].values())
        assert measured["comparison"]["directions"]["centroidHz"]["requested"] == "higher"
        print("PASS cross-process tracked wavetable and modulation comparison")
        assert "export_result" in start["tools"]
        assert "repeats" not in run("--describe", "export_result")["inputSchema"]["properties"]
        with tempfile.TemporaryDirectory() as temp:
            demo = Path(temp) / "原生 demo.wav"
            render = dict(wav=str(demo), preset=str(demo.with_suffix(".errasynth")), seconds=.6)
            run("export_result", data=dict(render, overwrite="false"), fail=True)
            assert not demo.exists()
            assert run("export_result", data=render)["ok"]
            assert demo.with_suffix(".errasynth").is_file() and demo.with_suffix(".match.json").is_file()
            original = demo.read_bytes()
            assert original[:4] == b"RIFF" and len(original) > 1024
            run("export_result", data=render, fail=True)
            assert demo.read_bytes() == original
            print("PASS pinned offline WAV, native preset, sidecar and overwrite refusal")
            path = str(Path(temp) / "试音 one.errasynth")
            request = Path(temp) / "request.json"
            request.write_text(json.dumps({"path": path}, ensure_ascii=False), encoding="utf-8-sig")
            run("save_preset", "--file", str(request))
            assert Path(path).stat().st_size > 0
            saved = run("get_status")
            run("wavetable", data=dict(action="generate", oscillator=1, harmonics=[1]))
            run("import_preset", data={"path": path})
            restored = run("get_status")
            assert restored["oscillators"] == saved["oscillators"] and saved["routes"] == restored["routes"]
            assert saved["oscillators"][1:] == before[1:]
        metrics = run("analyze_preset", data=dict(note=45, seconds=1, repeats=3))["metrics"]
        assert metrics["peakDb"]["median"] > -80
        print("PASS morph, routing, UTF-8 file arguments, preset reload and measured signal")
        with es.Client(second_port) as sibling:
            assert sibling.oscillator_status() == sibling_before
        proc.terminate()
        proc.wait(timeout=5)
        replacement = subprocess.Popen([probe], stdout=subprocess.PIPE, text=True, env=env)
        reused = int(replacement.stdout.readline().split()[-1])
        assert reused == int(port), "probe did not reuse the original port"
        with es.Client(reused) as new:
            assert new.hello()["instanceId"] != identity
            original = new.oscillator_status()
            run("wavetable", data=patch, fail=True)
            assert new.oscillator_status() == original
        print("PASS concurrent sibling isolation and real port reuse after restart")
    finally:
        for child in (replacement, second, proc):
            if child is not None and child.poll() is None:
                child.terminate()
                child.wait(timeout=5)


if __name__ == "__main__":
    test(Path(sys.argv[1]).resolve())
