"""Windows smoke test for the AI panel, same-port restarts and packaged Bridge.

Only disposable Windows profiles, in-memory probes and test-owned endpoints.
No DAW, user configuration, clipboard, real audio device or registry writes.
"""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

from release_smoke import profile


def test(probe, bridge, home):
    env = profile(home)
    data = Path(env["APPDATA"]) / "ErraSynth" / "instances"
    data.mkdir(parents=True)
    root = home / "FL Plugins" / "ErraSynth" / "ErraSynth"
    location = root / "AgentBridge"
    shutil.copytree(bridge.parent, location)
    app = root / probe.name
    shutil.copy2(probe, app)
    for dll in (probe.parent / "ErraSynth_artefacts/Release/Standalone").glob("*.dll"):
        shutil.copy2(dll, root / dll.name)
    env["PATH"] = os.pathsep.join((str(root), str(probe.parent), env.get("PATH", "")))
    exe = location / "ErraSynthBridge.exe"
    assert exe.is_file() and not (root / "ErraSynth.exe").exists()
    for sub in ("matching", "other"):
        (home / sub).mkdir()
    shutil.copy2(exe, home / "matching" / exe.name)
    (home / "other" / exe.name).write_bytes(b"unversioned test fixture, never executed")
    io = dict(cwd=home, env=env, encoding="utf-8", errors="replace")
    subprocess.run([app, "--bridge-location"], **io, check=True, timeout=15)
    # This method actually clicks TEST CONNECTION in an in-memory AgentPanel.
    subprocess.run([app, "--panel", "checked.png"], **io, check=True, timeout=20)
    assert (home / "checked.png").stat().st_size > 1000
    print("PASS native panel verified its local instance with the packaged Bridge")

    def call(*args, body=None, fail=False, seconds=10):
        cmd = [exe, *args]
        if body is not None:
            cmd.append("--stdin")
        # Keep identifiers, paths and any prompt content out of failure logs.
        try:
            result = subprocess.run(cmd, input=json.dumps(body) if body is not None else "",
                                    capture_output=True, **io, timeout=seconds)
        except subprocess.TimeoutExpired:
            raise AssertionError("packaged Bridge startup exceeded deadline") from None
        data = json.loads(result.stdout)
        assert result.returncode == (2 if fail else 0), data.get("code", "unexpected exit")
        return data

    with socket.socket() as held:
        held.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        held.bind(("127.0.0.1", 0))  # reserved, deliberately not listening
        assert held.getsockname()[1] != int(env["ERRA_SYNTH_PORT"])
        old = time.time() - 180
        fixtures = {}
        for i in range(110):
            path = data / f"fixture-{i}.json"
            payload = json.dumps(dict(app="ErraSynth", pid=os.getpid(), port=held.getsockname()[1]))
            path.write_text(payload, encoding="ascii")
            os.utime(path, (old, old))
            fixtures[path] = path.stat().st_mtime_ns
        proc = subprocess.Popen([app, "--handoff"], **io, stdout=subprocess.PIPE)
        try:
            with ThreadPoolExecutor(max_workers=1) as pool:
                try:
                    prompt = json.loads(pool.submit(proc.stdout.readline).result(timeout=12))
                    line = pool.submit(proc.stdout.readline).result(timeout=5)
                except TimeoutError:
                    proc.kill()
                    raise AssertionError("AI page did not present a target") from None
            assert all(s in prompt for s in ("--draft --help", "available=true", "saveAs", "--draft --file PLAN.json"))
            match = re.search(r"^& '((?:''|[^'])+)' --session (\d+) ([0-9a-f]{32})$", prompt, re.M)
            assert match and Path(match[1].replace("''", "'")) == exe
            port, identity = match[2], match[3]
            assert line.strip() == "PORT " + port and port == env["ERRA_SYNTH_PORT"]
            prefix = ["--session", port, identity]
            start = time.monotonic()
            reply = call(*prefix, seconds=8)
            elapsed = time.monotonic() - start
            assert reply.get("connected") and reply.get("instanceId") == identity
            assert reply.get("patch", {}).get("pluginKind") == "instrument"
            found = call("--discover")
            assert found["state"] == "ready" and found["count"] == 1
            item = found["instances"][0]
            assert item["pid"] == proc.pid and item["sessionArgs"] == prefix
            print(f"PASS pinned cold start with 110 old cards in {elapsed:.3f}s and matching discovery")
            def mod():
                return call(*prefix, "get_parameter", body={"names": ["mod_wheel"]})["mod_wheel"]
            initial = mod()
            wrong = ("1" if identity[0] == "0" else "0") + identity[1:]
            change = {"strict": True, "values": {"mod_wheel": 0.6}}
            denied = call("--session", port, wrong, "set_parameters", body=change, fail=True)
            assert denied.get("code") == "STALE_INSTANCE" and mod() == initial
            call(*prefix, "set_parameters", body=change)
            assert abs(mod() - 0.6) < 1e-6
            change["values"]["mod_wheel"] = initial
            call(*prefix, "set_parameters", body=change)
            assert mod() == initial
            assert all(p.stat().st_mtime_ns == stamp for p, stamp in fixtures.items())
            print("PASS rejected stale target, live MOD round trip and intact unrelated cards")
        finally:
            proc.kill()
            proc.wait(timeout=5)
            proc.stdout.close()


if __name__ == "__main__":
    if sys.platform != "win32" or not __debug__:
        raise SystemExit("Run on Windows with assertions enabled")
    probe, bridge = map(lambda p: Path(p).resolve(strict=True), sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="Bridge 校验 O'Brien ") as tmp:
        test(probe, bridge, Path(tmp).resolve())
