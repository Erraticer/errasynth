"""Probe a disposable host and the Python entry points in the extracted instruments."""
import contextlib
import io
import json
import math
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import time


def need(ok, reason):
    if not ok:
        raise SystemExit("Bridge: " + reason)


def run_cli(entry, work, env, *args, data=None, fail=False):
    cmd = [sys.executable, "-I", "-B", entry, *args]
    if data is not None:
        cmd.append("--stdin")
    result = sp.run(cmd, cwd=work, env=env, capture_output=True, timeout=25,
                    input=json.dumps(data).encode() if data is not None else b"")
    need(result.returncode == (2 if fail else 0), "unexpected CLI exit")
    return json.loads(result.stdout)


def exercise(call, pid, previous):
    deadline = time.monotonic() + 45
    while True:
        found = call("--discover")
        if found["state"] == "ready":
            break
        need(time.monotonic() < deadline, "discovery deadline")
        time.sleep(0.4)
    need(found["count"] == len(found["instances"]) == 1, "unexpected target count")
    item = found["instances"][0]
    session = ["--session", str(item["port"]), item["instanceId"]]
    ident = session[2]
    need(item["sessionArgs"] == session and item["pid"] == pid and item["pluginKind"] == "instrument"
         and item["version"] == "0.4.30" and "token" not in item
         and re.fullmatch("[0-9a-f]{32}", ident) and ident != "0" * 32 and ident != previous,
         "identity mismatch")
    hello = call(*session)
    need(hello.get("connected") and hello.get("instanceId") == ident, "session mismatch")
    status = call(*session, "get_status")
    need(status["current"]["pid"] == pid and status["current"]["port"] == item["port"], "wrong process")

    def read():
        return call(*session, "get_parameter", data={"names": ["mod_wheel"]})["mod_wheel"]

    def write(value, target=ident, fail=False):
        return call("--session", session[1], target, "set_parameters",
                    data={"strict": True, "values": {"mod_wheel": value}}, fail=fail)

    initial = read()
    need(math.isfinite(initial) and 0 <= initial <= 1 and read() == initial, "invalid initial MOD")
    value = 0.6 if initial < 0.5 else 0.2
    wrong = previous or (("1" if ident[0] == "0" else "0") + ident[1:])
    try:
        denied = write(value, wrong, True)
        need(denied.get("code") == "STALE_INSTANCE" and read() == initial, "stale ID not refused cleanly")
        write(value)
        need(abs(read() - value) < 1.e-6, "MOD was not applied")
    finally:
        write(initial)
    need(read() == initial, "MOD not restored")
    return ident


def run(host, files, mac, work):
    profile = work / "Bridge 回读"
    env = mac.probe_environment(profile)
    env.update(HOME=str(profile), CFFIXED_USER_HOME=str(profile), ERRA_SYNTH_SPLASH="0",
               PYTHONDONTWRITEBYTECODE="1")
    (profile / "offline.json").write_text('{"version":"0.4.30"}', encoding="utf8")
    entries = {}
    for fmt in mac.FORMATS:
        bundle = files["ErraSynth", fmt]
        entries[fmt] = bundle / "Contents/Resources/AgentBridge/tools/errasynth_mcp.py"
        version = run_cli(entries[fmt], profile, env, "--version")["bridgeVersion"]
        need(re.fullmatch(r"\d+\.\d+\.\d+", version), "invalid version")
        print("PASS packaged Python", fmt, version, flush=True)
    prev = None
    for index, fmt in enumerate(("Standalone", "VST3")):
        stop = profile / ("host-stop-" + str(index))
        need(not stop.exists(), "stale stop signal")
        proc = sp.Popen([host, "ErraSynth", files["ErraSynth", "VST3"], stop],
                        cwd=profile, env=env, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
        try:
            def call(*args, **kwargs):
                need(proc.poll() is None, "isolated VST3 host exited")
                return run_cli(entries[fmt], profile, env, *args, **kwargs)
            prev = exercise(call, proc.pid, prev)
            stop.touch()
            need(proc.wait(timeout=25) == 0, "unclean host shutdown")
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=10)
        print("PASS VST3 Bridge", index + 1, "discovery, read, stale ID, reversible MOD, clean close", flush=True)
    for fmt in mac.FORMATS:
        with contextlib.redirect_stdout(io.StringIO()):
            mac.bridge(files["ErraSynth", fmt], "ErraSynth", check=True)
