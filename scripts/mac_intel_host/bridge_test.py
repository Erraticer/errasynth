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


def panel_python():
    # Match PosixAgentPanel.h exactly, only in this disposable native job.
    for name in ("/opt/homebrew/bin/python3", "/usr/local/bin/python3", "/usr/bin/python3"):
        if Path(name).is_file():
            return name
    raise SystemExit("Bridge: panel Python not found")


def mcp(entry, work, env, python, version, target=None):
    from queue import Empty, Queue
    from threading import Thread

    env = dict(env, ERRASYNTH_PROFILE="sound", ERRASYNTH_HEARING="0")
    cmd = [python, "-I", "-B", "-X", "utf8", entry]
    proc = sp.Popen(cmd, cwd=work, env=env, stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.DEVNULL)
    replies = Queue()

    def read():
        for line in proc.stdout:
            replies.put(line)
        replies.put(None)

    reader = Thread(target=read, daemon=True)
    reader.start()

    def send(method, seq=None, **params):
        msg = dict(jsonrpc="2.0", method=method, params=params)
        if seq is not None:
            msg["id"] = seq
        proc.stdin.write(json.dumps(msg).encode() + b"\n")
        proc.stdin.flush()
        if seq is None:
            return
        try:
            line = replies.get(timeout=20)
        except Empty:
            raise SystemExit("Bridge: MCP reply timeout") from None
        need(line, "MCP closed before reply")
        reply = json.loads(line)
        need(reply.get("id") == seq and reply.get("jsonrpc") == "2.0" and "result" in reply, "MCP reply")
        return reply["result"]

    try:
        init = send("initialize", 1, protocolVersion="2025-06-18", capabilities={},
                    clientInfo=dict(name="ErraMacOffline", version="1"))
        need(init["serverInfo"] == {"name": "errasynth", "version": version} and
             init["protocolVersion"] == "2025-06-18", "MCP hello")
        send("notifications/initialized")
        names = {t["name"] for t in send("tools/list", 2)["tools"]}
        need({"list_instances", "get_status", "get_parameter", "set_parameters"} <= names and
             not names.intersection({"listen", "draft_preset"}), "MCP profile")
        if target:
            port, ident, pid = target
            result = send("tools/call", 3, name="get_status", arguments={"instance": f"port:{port}@{ident}"})
            need(not result.get("isError"), "MCP status failed")
            status = json.loads(result["content"][0]["text"])
            need(status["current"] == {"pid": pid, "port": port} and status["instanceId"] == ident,
                 "MCP wrong target")
        proc.stdin.close()
        need(proc.wait(timeout=10) == 0, "MCP exit")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait(timeout=10)
        reader.join(timeout=2)
        proc.stdout.close()
    print("PASS MCP stdio initialize, tools/list" + (", bound get_status" if target else ""), flush=True)


def run_cli(entry, work, env, *args, data=None, fail=False):
    cmd = [sys.executable, "-I", "-B", "-X", "utf8", entry, *args]
    if data is not None:
        cmd.append("--stdin")
    result = sp.run(cmd, cwd=work, env=env, capture_output=True, timeout=25,
                    input=json.dumps(data).encode() if data is not None else b"")
    need(result.returncode == (2 if fail else 0), "unexpected CLI exit")
    return json.loads(result.stdout)


def exercise(call, pid, previous, check_mcp=None):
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
         and item["version"] == "0.4.31" and "token" not in item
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

    if check_mcp:
        check_mcp((item["port"], ident, pid))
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
    (profile / "offline.json").write_text('{"version":"0.4.31"}', encoding="utf8")
    entries = {}
    python = panel_python()
    for fmt in mac.FORMATS:
        bundle = files["ErraSynth", fmt]
        entries[fmt] = bundle / "Contents/Resources/AgentBridge/tools/errasynth_mcp.py"
        version = run_cli(entries[fmt], profile, env, "--version")["bridgeVersion"]
        need(re.fullmatch(r"\d+\.\d+\.\d+", version), "invalid version")
        mcp(entries[fmt], profile, env, python, version)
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
            prev = exercise(call, proc.pid, prev, lambda target: mcp(entries[fmt], profile, env, python, version, target))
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
