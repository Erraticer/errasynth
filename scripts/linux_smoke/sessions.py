"""Run only from portable.py inside the extracted Linux candidate's private display."""
from pathlib import Path
import json
import re
import subprocess as sp
import tempfile
import time

HERE = Path(__file__).resolve().parent


def exercise(root, smoke):
    require = smoke.require
    output = {}
    for kind, rel in smoke.ARTIFACTS.items():
        app = root / rel.relative_to(smoke.RELEASE)
        solo = kind == "Standalone"
        base = app.parent if solo else app.parents[1] / "Resources"
        entry = base / "AgentBridge/tools/errasynth_mcp.py"
        count = 1 if solo else 2
        launch = [app] if solo else [HERE / "player", app.parents[2], "--bridge-pair"]
        with tempfile.TemporaryDirectory(prefix="连接 配置 ", dir=HERE) as profile, \
                tempfile.TemporaryDirectory(prefix="erra-null-", dir="/tmp") as alsa, \
                (HERE / (kind + "-sessions.log")).open("wb") as log:
            home = Path(profile)
            env = smoke.environment(home)
            pcm = Path(alsa) / "asound.conf"
            pcm.write_text('pcm.default { type null hint { show on description "ErraSynth CI" } }\n')
            env.update(ALSA_CONFIG_PATH=str(pcm), ERRASYNTH_HEARING="0", ERRASYNTH_PROFILE="sound",
                       ERRA_SYNTH_PORT="41960")
            prefix = ["/usr/bin/python3", "-I", "-B", "-X", "utf8", entry]

            def cli(*args, data=None, stale=False):
                cmd = [*prefix, *args]
                if data is not None:
                    cmd.append("--stdin")
                try:
                    r = sp.run(cmd, env=env, cwd=home, input=json.dumps(data).encode() if data else b"",
                               timeout=20, stdout=sp.PIPE, stderr=log)
                except sp.TimeoutExpired:
                    raise smoke.Failed("bridge_timeout") from None
                require(r.returncode == (2 if stale else 0), "unexpected_bridge_exit")
                result = json.loads(r.stdout)
                if stale:
                    require(result.get("code") == "STALE_INSTANCE", "wrong_refusal")
                return result

            def read(target):
                return cli(*target, "get_parameter", data={"name": "mod_wheel"})["value"]

            def change(target, value, **kw):
                return cli(*target, "set_parameters", data={"strict": True, "values": {"mod_wheel": value}}, **kw)

            def check(values, expected):
                require(len(values) == len(expected) and all(abs(a-b) < 1e-6 for a, b in zip(values, expected)),
                        "mod_readback_or_sibling_changed")

            previous = set()
            stop = home / "finish-host"
            for attempt in range(2):
                print("sessions", kind, "reopen" if attempt else "fresh", flush=True)
                if stop.exists():
                    stop.unlink()
                proc = sp.Popen(launch, env=env, cwd=home, stdin=sp.DEVNULL, stdout=log, stderr=sp.STDOUT)
                try:
                    deadline = time.monotonic() + 70
                    while time.monotonic() < deadline:
                        require(proc.poll() is None, "session_child_exit")
                        found = cli("--discover")
                        cards = found["instances"]
                        if (len(cards) == count and found["state"] == ("ready" if solo else "choose")
                                and all(c["pid"] == proc.pid for c in cards)
                                and (not solo or smoke.visible(proc.pid, env))):
                            break
                        time.sleep(0.35)
                    else:
                        raise smoke.Failed("missing_live_targets")
                    cards.sort(key=lambda c: c["port"])
                    ids = {c["instanceId"] for c in cards}
                    require(len(ids) == count == len({c["port"] for c in cards}) and ids.isdisjoint(previous)
                            and all(re.fullmatch("[0-9a-f]{32}", i) for i in ids), "identity_reuse")
                    targets = [("--session", str(c["port"]), c["instanceId"]) for c in cards]
                    original = [read(t) for t in targets]
                    for c, t in zip(cards, targets):
                        hello = cli(*t)
                        require(c["version"] == smoke.VERSION and hello.get("connected") is True
                                and hello["instanceId"] == t[-1] and hello["target"] == "port:" + t[1]
                                and hello["version"] == smoke.VERSION and hello["patch"]["pluginKind"] == "instrument"
                                and not hello["patch"].get("unavailable")
                                and len(hello["patch"]["oscillators"]) == 3, "partial_session")
                        catalog = cli(*t, "modules", data={"action": "list"})
                        require(set(catalog["available"]) == {"factory:" + s for s in
                                ("color_machine", "duck_shape", "glitch_crush", "lofi_tape", "Tidefold", "tide_teeth")},
                                "wrong_bundle_resources")
                    check([read(t) for t in targets], original)
                    for i, t in enumerate(targets):
                        wrong = targets[1-i][-1] if not solo else ("a" if t[-1][0] != "a" else "b") + t[-1][1:]
                        val = 0.625 if original[i] < 0.5 else 0.25
                        for identity in {wrong, *previous}:
                            change((*t[:2], identity), val, stale=True)
                        check([read(x) for x in targets], original)
                        try:
                            actual = change(t, val)
                            check([actual["mod_wheel"]], [val])
                            expected = original.copy()
                            expected[i] = val
                            check([read(x) for x in targets], expected)
                        finally:
                            change(t, original[i])
                        check([read(x) for x in targets], original)
                    previous = ids
                    require(proc.poll() is None, "session_child_lost")
                finally:
                    if proc.poll() is None:
                        if solo:
                            proc.terminate()
                        else:
                            stop.touch(exist_ok=False)
                        try:
                            proc.wait(timeout=20)
                        except sp.TimeoutExpired:
                            proc.kill()
                            proc.wait(timeout=10)
                            raise smoke.Failed("session_shutdown_timeout") from None
                require(proc.returncode in ((0, -15) if solo else (0,)), "session_shutdown_failed")
            output[kind] = dict(processes=2, concurrent=count, full_sessions=count * 2, mod_restored=True,
                                sibling_id_rejected=not solo, old_ids_rejected=True, module_count=6)
    return output
