"""Run against a disposable ErraAgentProbe and optionally a standalone executable."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time
import errasynth_client as es
import errasynth_mcp as mcp


@contextmanager
def launch(exe, *args):
    with tempfile.TemporaryDirectory() as tmp:
        env = dict(os.environ, ERRA_SYNTH_PORT="41672")
        for key in ("AI_SESSION", "SYNTH_SETTINGS", "SYNTH_CONTENT", "SYNTH_SERUM",
                    "SYNTH_SERUM2", "SYNTH_VITAL"):
            path = Path(tmp, key)
            path.mkdir()
            env["ERRA_" + key + "_DIR"] = str(path)
        cards = Path(tmp, "cards")
        cards.mkdir()
        env["ERRA_TEST_PRIVATE_CARDS"] = str(cards)
        startup = None
        if os.name == "nt":
            startup = sp.STARTUPINFO()
            startup.dwFlags |= sp.STARTF_USESHOWWINDOW
            startup.wShowWindow = 0
        proc = sp.Popen([str(Path(exe).resolve()), *args], cwd=tmp, env=env,
                        stdout=sp.PIPE, stdin=sp.PIPE, text=True, startupinfo=startup)
        try:
            ports = []
            if args:
                line = proc.stdout.readline().split()
                assert line and line[0] in ("PORT", "PAIR"), line
                ports = list(map(int, line[1:]))
            clients = []
            until = time.monotonic() + 15
            while time.monotonic() < until and proc.poll() is None:
                files = {}
                for root in [cards, *map(Path, es.instance_dirs())]:
                    for mask in (f"{proc.pid}.json", f"{proc.pid}-*.json"):
                        for f in root.glob(mask):
                            info = json.loads(f.read_text(encoding="utf-8-sig"))
                            if info["pid"] == proc.pid:
                                files[info["port"]] = info["token"]
                if files and (not ports or all(p in files for p in ports)):
                    for port in (ports or list(files)):
                        assert 41672 <= port < 41700
                        c = es.Client(port, files[port])
                        assert c.hello()["pid"] == proc.pid and c.expected_instance_id
                        clients.append(c)
                    break
                time.sleep(.01)
            assert clients, (proc.pid, proc.poll())
            yield proc, clients
        finally:
            if proc.poll() is None:
                proc.terminate()
            proc.wait(timeout=5)


def release(proc):
    proc.stdin.write("\n")
    proc.stdin.flush()


def measure(c, mode):
    session = mcp._session_client.set(c)
    target = mcp._instance_spec.set(f"port:{c.port}")
    try:
        start = time.monotonic()
        try:
            result = json.loads(mcp.tool_analyze_preset(dict(isolated=True, repeats=3)))
        except es.ErraSynthError as exc:
            print(mode, exc.code, round((time.monotonic()-start)*1000, 1), str(exc)[:70])
            return exc.code
        elapsed = (time.monotonic()-start)*1000
        assert result["instanceId"] == c.expected_instance_id
        assert result["metrics"]["fullPeak"]["min"] > 1e-5
        for osc in (1, 2, 3):
            wave = c.wave_frame(osc, 0)
            assert wave["oscillator"] == osc and not wave["applied"]
        print(mode, "OK", round(elapsed, 1), "OSC 1/2/3")
        return "OK"
    finally:
        mcp._session_client.reset(session)
        mcp._instance_spec.reset(target)


def refused(fn, expected):
    try:
        fn()
    except es.ErraSynthError as exc:
        assert exc.code in expected, (exc.code, str(exc))
        print("refused", exc.code)
    else:
        raise AssertionError("unexpected success")


def run(probe, standalone=None, baseline=False):
    failures = []
    def check(c, mode, expected="OK"):
        if measure(c, mode) != expected:
            failures.append(mode)

    modes = ["late", "callback", "ready", "suspended"]
    if not baseline:
        modes.extend(["never", "released", "held"])
    for mode in modes:
        for _ in range(4 if mode in ("late", "callback", "ready") else 1):
            with launch(probe, "--snapshot-start", mode) as (p, (c,)):
                release(p)
                start = time.monotonic()
                check(c, mode, {"never": "AUDIO_NOT_READY", "released": "AUDIO_NOT_READY",
                                "held": "CALLBACK_BUSY", "suspended": "PATCH_BUSY"}.get(mode, "OK"))
                elapsed = time.monotonic() - start
                if mode in ("never", "held", "released"):
                    assert .55 < elapsed < 1.5, elapsed
                if mode == "suspended":
                    assert elapsed < .5, elapsed
    if standalone:
        for _ in range(8):
            with launch(standalone) as (_, (c,)):
                check(c, "standalone")
    with launch(probe, "--pair") as (_, (a, b)):
        assert a.expected_instance_id != b.expected_instance_id
        check(a, "pair-a")
        check(b, "pair-b")
        b.expected_instance_id = a.expected_instance_id
        refused(lambda: b.analyze(isolated=True), {"STALE_INSTANCE"})
    refused(lambda: a.analyze(isolated=True), {"UNREACHABLE", "TIMEOUT"})
    if not baseline:
        with launch(probe, "--shutdown") as (p, (c,)):
            start = time.monotonic()
            refused(lambda: c.analyze(isolated=True), {"SNAPSHOT_UNAVAILABLE"})
            elapsed = time.monotonic() - start
            assert 4.8 <= elapsed <= 6, elapsed
            print("stalled message queue ms", round(elapsed * 1000, 1))
            release(p)
            assert p.wait(timeout=5) == 0
    with launch(probe, "--shutdown") as (p, (c,)), ThreadPoolExecutor(1) as pool, tempfile.TemporaryDirectory() as tmp:
        # Save owns the real patch reservation while its message is queued.
        target = Path(tmp, "cancel.errasynth")
        save = pool.submit(c.save_preset, str(target), snapshot=True)
        time.sleep(.1)
        start = time.monotonic()
        refused(lambda: c.analyze(isolated=True), {"PATCH_BUSY"})
        elapsed = time.monotonic() - start
        assert elapsed < .4
        print("patch reservation ms", round(elapsed * 1000, 1))
        release(p)
        assert p.wait(timeout=5) == 0 and not target.exists()
        assert save.exception(timeout=2)
    with launch(probe, "--shutdown") as (p, (c,)), ThreadPoolExecutor(1) as pool:
        task = pool.submit(c.analyze, isolated=True)
        time.sleep(.1)
        refused(lambda: c.call(cmd="undo", timeout=.2), {"PATCH_BUSY"})
        release(p)
        assert p.wait(timeout=5) == 0
        refused(task.result, {"UNREACHABLE", "INSTANCE_CLOSING", "COMMAND_FAILED"} if baseline
                else {"UNREACHABLE", "INSTANCE_CLOSING"})
        print("close", p.stdout.read().strip())
    if not baseline:
        assert not failures, failures


if __name__ == "__main__":
    run(*[arg for arg in sys.argv[1:] if arg != "--baseline"], baseline="--baseline" in sys.argv)
