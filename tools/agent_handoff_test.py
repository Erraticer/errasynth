"""Exercise the AI-page prompt against a disposable probe and packaged Bridge."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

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
        assert start["connected"] and start["instanceId"] == identity and "listen" not in start["tools"]
        assert "wave_frame" in run("--guide", "frames")["guide"]
        assert run("--describe", "wavetable")["name"] == "wavetable"
        print("PASS AI page to packaged Bridge, pinned identity and on-demand help")
        before = run("get_status")["oscillators"]
        second = subprocess.Popen([probe], stdout=subprocess.PIPE, text=True, env=env)
        second_port = int(second.stdout.readline().split()[-1])
        assert second_port != int(port)
        found = subprocess.run([bridge, "--discover"], capture_output=True, text=True,
                               encoding="utf-8", env=env, timeout=15, check=True)
        instances = json.loads(found.stdout)["instances"]
        assert {int(port), second_port} <= {i["port"] for i in instances}
        assert any(i["port"] == int(port) and i["instanceId"] == identity for i in instances)
        assert all("token" not in i for i in instances)
        with es.Client(second_port) as sibling:
            sibling_before = sibling.oscillator_status()
            assert sibling.hello()["instanceId"] != identity
        patch = dict(action="generate", oscillator=1, harmonics=[1], endHarmonics=[1, .6, .3], frames=12)
        stale = prefix[:-1] + ["0" * 32]
        run("wavetable", cmd=stale, data=patch, fail=True)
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
        assert run("wavetable", data=patch)["renderChanged"]
        run("connect_modulation", data=dict(source="lfo_1", destination="osc_1_wave_frame", amount=.2))
        with tempfile.TemporaryDirectory() as temp:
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
