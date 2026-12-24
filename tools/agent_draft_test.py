"""Windows integration checks. Pass the probe and a Bridge with its draft worker."""
import contextlib
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time
from unittest.mock import patch

import agent_draft as draft
import errasynth_client as es
import errasynth_mcp as mcp


def step(tool, **kwargs):
    return {"tool": tool, "arguments": kwargs}


def no_profiles(root):
    return not any((root / "Temp").glob("ErraDraft-*"))


def wait_for(predicate):
    for _ in range(100):
        if predicate():
            return
        time.sleep(.05)
    assert predicate()


@contextlib.contextmanager
def child(command, env):
    p = sp.Popen(command, stdin=sp.PIPE, stdout=sp.PIPE, encoding="utf-8", env=env,
                 creationflags=sp.CREATE_NO_WINDOW)
    try:
        yield p
    finally:
        p.stdin.close()
        try:
            p.wait(4)
        except sp.TimeoutExpired:
            p.kill()
            p.wait()
        p.stdout.close()


def state(c):
    return (c.hello()["instanceId"], c.schema(), c.mod_list(), c.oscillator_status(), c.undo("info"))


def packaged(root, probe, bridge, env):
    env = dict(env, ERRASYNTH_PROFILE="sound", PATH=os.path.join(os.environ["SystemRoot"], "System32"))
    dest = root / "中文 草稿.errasynth"
    read = step("get_parameter", name="osc_1_level")
    edit = step("set_parameters", values={"osc_1_level": .41})
    query = {"steps": [edit, read]}
    plan = root / "plan.json"
    plan.write_text(json.dumps(query), encoding="utf-8-sig")
    cli = sp.run([bridge, "--draft", "--file", plan], capture_output=True, env=env,
                 encoding="utf-8", timeout=25, check=True)
    assert abs(json.loads(cli.stdout)["results"][1]["value"] - .41) < .0001
    assert no_profiles(root)
    help_result = sp.run([bridge, "--draft", "--help"], capture_output=True, env=env,
                         encoding="utf-8", timeout=15, check=True)
    guide = json.loads(help_result.stdout)
    assert guide["available"] and guide["inspect"] == "--draft --describe TOOL" and no_profiles(root)
    cli_plan = guide["example"]
    cli_dest = root / "A.01 草稿.errasynth"
    cli_plan["saveAs"] = str(cli_dest)
    example = sp.run([bridge, "--draft", "--stdin"], input=json.dumps(cli_plan), capture_output=True,
                     env=env, encoding="utf-8", timeout=25, check=True)
    assert json.loads(example.stdout)["saved"]["presetName"] == cli_dest.stem
    assert json.loads(cli_dest.read_bytes())["preset_name"] == cli_dest.stem
    schema = sp.run([bridge, "--draft", "--describe", "wavetable"], capture_output=True, env=env,
                    encoding="utf-8", timeout=15, check=True)
    props = json.loads(schema.stdout)["properties"]
    assert "instance" not in props and set(props["action"]["enum"]) == {"generate", "status"}
    print("PASS no-instance CLI with no developer PATH")

    with child([bridge], env) as server:
        def rpc(method, **params):
            server.stdin.write(json.dumps(dict(id=1, jsonrpc="2.0", method=method, params=params)) + "\n")
            server.stdin.flush()
            return json.loads(server.stdout.readline())["result"]

        def call(tool="draft_preset", error=None, **kwargs):
            r = rpc("tools/call", name=tool, arguments=kwargs)
            if error:
                assert r["isError"] and (error is True or r["structuredContent"]["code"] == error), r
                return
            assert not r.get("isError"), r
            return json.loads(r["content"][0]["text"])

        rpc("initialize")
        tools = {t["name"]: t for t in rpc("tools/list")["tools"]}
        assert "instance" not in tools["draft_preset"]["inputSchema"]["properties"]
        discovery = call("list_instances")
        assert discovery["count"] == 0 and discovery["offlineDraft"]["entry"] == "draft_preset", discovery
        assert no_profiles(root)
        started = time.monotonic()
        key = call(keep=True)["draftId"]
        print("PASS cold private MCP handshake ms", round((time.monotonic() - started) * 1000))
        assert call("list_instances")["count"] == 0
        call(keep=True, error="PATCH_BUSY")
        call(draftId="stale", close=True, error="DRAFT_EXPIRED")
        call(draftId=key, close=True)
        call(draftId=key, steps=[read], error="DRAFT_EXPIRED")
        assert no_profiles(root)
        print("PASS discovery, single slot, explicit discard, stale ID and cleanup")

        with contextlib.ExitStack() as peers:
            clients = []
            # Do not race both probes for the same registration and startup port.
            for offset in (0, 50):
                peer_env = dict(env, ERRA_SYNTH_PORT=str(int(env["ERRA_SYNTH_PORT"]) + offset))
                p = peers.enter_context(child([probe, "--workflow"], peer_env))
                ready = p.stdout.readline().split()
                assert ready and ready[-1].isdigit(), ("probe startup", ready, p.poll())
                port = int(ready[-1])
                card = root / f"AppData/Roaming/ErraSynth/instances/{p.pid}.json"
                c = es.Client(port, token=json.loads(card.read_bytes())["token"])
                assert c.hello()["pid"] == p.pid
                clients.append(c)
            multi = sp.run([bridge, "--discover"], capture_output=True, env=env,
                           encoding="utf-8", timeout=15, check=True)
            found = json.loads(multi.stdout)
            assert found["count"] == 2 and found["offlineDraft"]["inspect"] == guide["inspect"]
            print("PASS multi-instance CLI help, executable example and dotted Unicode preset name")
            before = [state(c) for c in clients]
            target = f"port:{clients[0].port}"
            assert call("list_instances")["count"] == 2
            for payload in [dict(instance=target, steps=[edit]),
                            dict(steps=[step("set_parameters", instance=target, values={"osc_1_level": 0})]),
                            dict(steps=[step("save_preset", path=str(dest))]),
                            dict(steps=[step("set_parameters", values={}, strict=False)]),
                            dict(steps=[step("analyze_preset", path=str(dest))]),
                            dict(steps=[step("wavetable", action="save")])]:
                call(error="BAD_ARGUMENT", **payload)
            assert no_profiles(root)
            key = call(steps=[edit, step("wavetable", action="generate", oscillator=1, frames=4,
                                        harmonics=[1, .25], endHarmonics=[1, .5, .1]),
                              step("connect_modulation", source="lfo_1", destination="osc_1_wave_frame", amount=.35)],
                       keep=True)["draftId"]
            assert call("list_instances")["count"] == 2
            start = time.monotonic()
            check = call(draftId=key, steps=[read, step("list_modulation_connections"),
                                              step("analyze_preset", seconds=.15)], saveAs=str(dest))
            elapsed = round((time.monotonic() - start) * 1000)
            assert abs(check["results"][0]["value"] - .41) < .0001 and check["saved"]["snapshot"]
            assert dest.is_file() and no_profiles(root)
            assert check["saved"]["presetName"] == dest.stem == json.loads(dest.read_bytes())["preset_name"]
            assert [state(c) for c in clients] == before
            print("PASS two untouched instances, retained edit, wavetable, LFO, analysis and save ms", elapsed)
            original = dest.read_bytes()
            call(steps=[edit], saveAs=str(dest), error="BAD_ARGUMENT")
            call(steps=[edit, step("set_parameters", values={"osc_1_level": .39, "bogus_control": 1})],
                 saveAs=str(root / "failed.errasynth"), keep=True, error=True)
            assert not (root / "failed.errasynth").exists() and no_profiles(root)
            assert dest.read_bytes() == original and [state(c) for c in clients] == before
            print("PASS fresh file, invalid batch discarded, live state and undo unchanged")

        with child([probe], env) as reload:
            port = int(reload.stdout.readline().split()[-1])
            card = root / f"AppData/Roaming/ErraSynth/instances/{reload.pid}.json"
            c = es.Client(port, token=json.loads(card.read_bytes())["token"])
            assert c.hello()["pid"] == reload.pid
            assert c.import_preset(str(dest))["imported"]
            assert abs(c.get("osc_1_level") - .41) < .0001
            assert c.mod_list() == check["results"][1]
            baseline = state(c)
            named = root / "Named.errasynth"
            c.call(cmd="saveSnapshot", path=str(named), nameFromFile=True)
            regular = root / "Backup.errasynth"
            c.save_preset(str(regular), snapshot=True)
            named_data = json.loads(named.read_bytes())
            backup_data = json.loads(regular.read_bytes())
            assert named_data.pop("preset_name") == named.stem
            assert backup_data.pop("preset_name") == dest.stem
            assert named_data == backup_data and state(c) == baseline
            print("PASS named copy alters only preset_name, ordinary snapshot and live patch unchanged")
            print("PASS fresh processor reload and modulation round-trip")
        call(keep=True)
    assert server.returncode == 0
    wait_for(lambda: no_profiles(root))
    print("PASS retained draft closed on stdio EOF")


def lifecycle(root, bridge):
    os.environ["ERRA_DEV_DRAFT_WORKER"] = str(bridge.with_name("ErraDraft.exe"))
    tempfile.tempdir = str(root / "Temp")
    try:
        with patch.object(draft, "IDLE_SECONDS", .15):
            mcp.tool_draft_preset({"keep": True})
            p = draft.slot.worker.process
            wait_for(lambda: no_profiles(root))
            assert p.poll() is not None
        with patch.object(draft, "START_SECONDS", 0):
            try:
                mcp.tool_draft_preset({"keep": True})
                raise AssertionError("startup deadline ignored")
            except es.ErraSynthError as e:
                assert e.code == "DRAFT_START"
            assert no_profiles(root)
        key = json.loads(mcp.tool_draft_preset({"keep": True}))["draftId"]
        p = draft.slot.worker.process
        p.kill()
        p.wait()
        try:
            mcp.tool_draft_preset({"draftId": key, "steps": [step("wavetable")]})
            raise AssertionError("dead worker accepted")
        except es.ErraSynthError as e:
            assert e.code == "DRAFT_EXPIRED"
        assert no_profiles(root)
        print("PASS shortened idle expiry, startup deadline and worker crash")
    finally:
        draft.slot.shutdown()
        tempfile.tempdir = None


if __name__ == "__main__":
    probe, bridge = map(lambda arg: Path(arg).resolve(), sys.argv[1:])
    with tempfile.TemporaryDirectory(dir=Path.home(), prefix="草稿 QA ") as tmp:
        root = Path(tmp)
        env = draft.profile_env(root)
        packaged(root, probe, bridge, env)
        lifecycle(root, bridge)
