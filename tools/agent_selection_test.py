"""Offline targeting regression. Uses real dispatch, private cards and in-memory replies only."""
import contextlib
import contextvars
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor
from unittest.mock import patch

import errasynth as cli
import errasynth_client as es
import errasynth_mcp as mcp


def check(folder):
    live, writes, probes = {}, [], []
    commands = []
    a, b = 47001, 47002
    responses = threading.local()

    def card(port, pid, identity, age=1, kind="instrument"):
        live[port] = dict(ok=True, pid=pid, pluginKind=kind, preset="Same", protocol=1,
                          version="0.4.19" if port == a else "0.4.23", instanceId=identity,
                          capabilities={"strictBatch": True, "moduleRack": True})
        f = folder / f"{pid}-{port}-fixture.json"
        f.write_text(json.dumps(dict(pid=pid, port=port, token="never-show-fixture")))
        os.utime(f, (1700000000 + age,) * 2)

    def wire(port, request, **kw):
        if port not in live:
            raise es.ErraSynthError("gone", "UNREACHABLE") from ConnectionRefusedError()
        info = live[port]
        if isinstance(info, Exception):
            raise info
        if request.get("expectedInstanceId", info["instanceId"]) != info["instanceId"]:
            return dict(ok=False, code="STALE_INSTANCE", error="changed")
        if request["cmd"] == "hello":
            probes.append(port)
            return dict(info)
        assert request["cmd"] in ("get", "set", "setManyStrict", "modules", "setPresetParameters",
                                  "previewParameters", "applyParameterPreview"), request
        assert request.get("expectedInstanceId") == info["instanceId"] and info["instanceId"]
        commands.append(request["cmd"])
        if request["cmd"] == "get":
            assert info["capabilities"].get("parameterReadback")
            assert set(request) == {"cmd", "checkId", "expectedInstanceId"}
            if request["checkId"] != "cd" * 16:
                return dict(ok=False, code="CHECK_UNAVAILABLE", error="unknown check")
            return dict(ok=True, state="changed", differences={"osc_1_level": {"expected": .42, "current": .61}})
        if request["cmd"] == "previewParameters":
            reply = dict(ok=True, valid=True, applied={}, changes={}, presetEdit=request.get("presetEdit", False))
            if reply["presetEdit"] and info["capabilities"].get("applyParameterPreview"):
                reply["previewId"] = "ab" * 16
            return reply
        if request["cmd"] == "applyParameterPreview":
            assert "values" not in request and request["previewId"] == "ab" * 16
            if info["capabilities"].get("previewAudioGuard") and not request.get("allowStoppedAudio"):
                return dict(ok=False, code="PREVIEW_NEEDS_AUDIO", error="Resume processing.", applied={})
        writes.append((port, info["instanceId"]))
        if request["cmd"] == "applyParameterPreview" and info["capabilities"].get("parameterReadback"):
            return dict(ok=True, applied={"osc_1_level": .42}, checkId="cd" * 16, checkExpiresInSeconds=300)
        return dict(ok=True, name=request.get("name"), applied=request.get("values"), value=request.get("value"))

    def rpc(name="set_parameters", /, **extra):
        args = {"values": {"osc_1_level": .42}, "strict": True} if name == "set_parameters" else {}
        responses.last = None
        mcp.handle({"id": 1, "jsonrpc": "2.0", "method": "tools/call",
                    "params": {"name": name, "arguments": dict(args, **extra)}})
        r = responses.last
        assert "never-show-fixture" not in json.dumps(r)
        return r["structuredContent"] if r["isError"] else json.loads(r["content"][0]["text"])

    def command(*argv):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = cli.main(list(argv))
        assert "never-show-fixture" not in buf.getvalue()
        return rc, json.loads(buf.getvalue())

    def session(identity):
        data = '{"values":{"osc_1_level":0.42},"strict":true}'
        buf = io.StringIO()
        with patch.object(sys, "stdin", io.StringIO(data)), contextlib.redirect_stdout(buf):
            rc = contextvars.Context().run(mcp.run_session, [str(b), identity, "set_parameters", "--stdin"])
        return rc, json.loads(buf.getvalue())

    def refused(fn, code="AMBIGUOUS_INSTANCE"):
        n = len(writes)
        result = fn()
        if isinstance(result, tuple):
            rc, result = result
            assert rc != 0
        assert len(writes) == n and result.get("code") == code, result
        return result

    def edited(fn, target):
        n = len(writes)
        result = fn()
        if isinstance(result, tuple):
            assert result[0] == 0, result
        assert writes[n:] == [target], (writes[n:], result)

    cmd = ("set", "osc_1_level", ".42")
    old, new = (a, "A"), (b, "B")
    port = "port:47002"
    with patch.object(es, "instance_dirs", return_value=[str(folder)]), \
         patch.object(es, "_talk", side_effect=wire), \
         patch.object(mcp, "reply", lambda _, r: setattr(responses, "last", r)), \
         patch.object(mcp.draft, "worker_path", return_value=None), \
         patch.object(mcp, "_first_patch", return_value={"capabilities": {"waveRank": False}}), \
         patch.dict(os.environ, ERRA_SYNTH_PORT="", ERRA_SYNTH_PID="", ERRASYNTH_PROFILE="sound"):
        mcp.reset_client()
        card(a, 9020, "A", 3)
        # Explicit selectors require confirmation even with just one instance.
        assert command("info", "--port", str(a))[0] == 0
        assert command("info", "--index", "0")[0] == 0
        for fn in (lambda: command(*cmd, "--index", "0"),
                   lambda: command(*cmd, "--port", str(a)), lambda: rpc(instance="port:47001")):
            err = refused(fn)
            only, = err["instances"]
            assert only["cliArgs"] == ["--port", str(a), "--instance-id", "A"]
            assert only["editTarget"] == "port:47001@A"
            assert "--port 47001 --instance-id A" in str(err)
        edited(rpc, old)
        edited(lambda: command(*cmd), old)
        edited(lambda: command(*cmd, "--index", "0", "--instance-id", "A"), old)
        print("PASS single, explicit confirmation, reads and implicit edits")
        card(b, 4001, "B", 2)
        for fn in (rpc, lambda: command(*cmd), lambda: command("raw", '{"cmd":"set"}')):
            err = refused(fn)
            assert err["state"] == "choose" and {t["port"] for t in err["instances"]} == {a, b}
        mcp.reset_client()
        refused(rpc)
        refused(lambda: command("skin", "style", "radius=6"))
        refused(lambda: rpc("undo", action="undo"))
        refused(lambda: rpc("modules", action="load"))
        listing = rpc("list_instances")
        assert listing["state"] == "choose" and not any(x["current"] for x in listing["instances"])
        assert len(command("instances")[1]) == 2
        assert mcp._discovery(cli=True)["state"] == "choose"
        target = next(x["editTarget"] for x in listing["instances"] if x["port"] == b)
        refused(lambda: rpc(instance=port))
        choice, = refused(lambda: command(*cmd, "--port", str(b)))["instances"]
        assert choice["sessionArgs"] == ["--session", str(b), "B"]
        edited(lambda: command(*choice["cliArgs"], *cmd), new)
        edited(lambda: command(*cmd, "--index", "1", "--instance-id", "B"), new)
        refused(lambda: command(*cmd, "--index", "0", "--instance-id", "B"), "STALE_INSTANCE")
        print("PASS multi, copied arguments, index mismatch")
        edited(lambda: rpc(instance=target), new)
        edited(lambda: command(*cmd, "--port", str(b), "--instance-id", "B"), new)
        edited(lambda: command("--pid", "4001", *cmd), new)
        edited(lambda: session("B"), new)
        refused(lambda: rpc(instance=target, presetEdit=True), "UNSUPPORTED")
        refused(lambda: command("setmany", "--preset-edit", "osc_1_level=.42", *choice["cliArgs"]), "UNSUPPORTED")
        live[b]["capabilities"].update(presetEdit=True, parameterPreview=True)
        refused(lambda: rpc(instance=target, presetEdit="false"), "BAD_ARGUMENT")
        n = len(writes)
        preview = rpc(instance=target, presetEdit=True, dryRun=True)
        assert preview["valid"] and preview["presetEdit"] is True
        assert len(writes) == n and commands[-1] == "previewParameters"
        assert "next" not in preview and "previewId" not in preview
        apply = "apply_parameter_preview"
        pid = "ab" * 16
        refused(lambda: rpc(apply, instance=target, previewId=pid), "UNSUPPORTED")
        refused(lambda: command("apply-preview", pid, *choice["cliArgs"]), "UNSUPPORTED")
        live[b]["capabilities"]["applyParameterPreview"] = True
        plan = rpc(instance=target, presetEdit=True, dryRun=True)
        assert plan["next"] == {"tool": apply, "arguments": {"previewId": pid, "instance": target}}
        assert len(writes) == n
        refused(lambda: rpc(apply, instance=target, previewId="bad"), "BAD_ARGUMENT")
        refused(lambda: rpc(apply, instance=target, previewId=pid, values={}), "BAD_ARGUMENT")
        refused(lambda: rpc(instance=target, previewId=pid), "BAD_ARGUMENT")
        refused(lambda: rpc(instance=target, audition={"source": "demo"}), "BAD_ARGUMENT")
        refused(lambda: rpc("reset_parameters", instance=target, audition={}), "BAD_ARGUMENT")
        for extra in ({"dryRun": True}, {"dry_run": True}, {"presetEdit": True}):
            refused(lambda: rpc("set_parameter", instance=target, name="osc_1_level", value=.2, **extra), "BAD_ARGUMENT")
        refused(lambda: rpc(instance=target, dryRun=True, presetEdit=True, audition={"source": "project"}), "UNSUPPORTED")
        edited(lambda: rpc(apply, **plan["next"]["arguments"]), new)
        edited(lambda: command("apply-preview", pid, *choice["cliArgs"]), new)
        assert commands[-2:] == ["applyParameterPreview", "applyParameterPreview"]
        refused(lambda: rpc(apply, instance=target, previewId=pid, allowStoppedAudio=True), "UNSUPPORTED")
        live[b]["capabilities"]["previewAudioGuard"] = True
        for bad in ("true", 1, None, {}, []):
            refused(lambda: rpc(apply, instance=target, previewId=pid, allowStoppedAudio=bad), "BAD_ARGUMENT")
        refused(lambda: rpc(instance=target, allowStoppedAudio=True), "BAD_ARGUMENT")
        refused(lambda: rpc("set_parameter", instance=target, name="osc_1_level", value=.1,
                            allowStoppedAudio=True), "BAD_ARGUMENT")
        held = refused(lambda: rpc(apply, **plan["next"]["arguments"]), "PREVIEW_NEEDS_AUDIO")
        assert held["applied"] == {} and "checkId" not in held
        refused(lambda: rpc(apply, **plan["next"]["arguments"], allowStoppedAudio=False), "PREVIEW_NEEDS_AUDIO")
        refused(lambda: command("apply-preview", pid, *choice["cliArgs"]), "PREVIEW_NEEDS_AUDIO")
        edited(lambda: rpc(apply, **plan["next"]["arguments"], allowStoppedAudio=True), new)
        edited(lambda: command("apply-preview", pid, "--allow-stopped-audio", *choice["cliArgs"]), new)
        live[b]["capabilities"].pop("previewAudioGuard")
        check = "cd" * 16
        get = "get_parameter"
        refused(lambda: rpc(get, instance=target, checkId=check), "UNSUPPORTED")
        refused(lambda: command("get", "--check-id", check, *choice["cliArgs"]), "UNSUPPORTED")
        live[b]["capabilities"]["parameterReadback"] = True
        result = rpc(apply, **plan["next"]["arguments"])
        assert result["readback"] == {"tool": get, "arguments": {"instance": target, "checkId": check}}
        n = len(writes)
        answer = rpc(get, **result["readback"]["arguments"])
        assert answer["state"] == "changed" and answer["differences"]["osc_1_level"]["current"] == .61
        assert command("get", "--check-id", check, *choice["cliArgs"]) == (0, answer)
        assert commands[-2:] == ["get", "get"] and len(writes) == n
        refused(lambda: rpc(get, instance=target, checkId=pid), "CHECK_UNAVAILABLE")
        refused(lambda: rpc(get, instance="port:47002@A", checkId=check), "STALE_INSTANCE")
        refused(lambda: rpc(get, instance=port, checkId=check), "BAD_ARGUMENT")
        refused(lambda: rpc(get, checkId=check), "BAD_ARGUMENT")
        refused(lambda: rpc(get, instance=target, checkId=check, names=[]), "BAD_ARGUMENT")
        refused(lambda: rpc(get, instance=target, checkId="123"), "BAD_ARGUMENT")
        refused(lambda: rpc(instance=target, checkId=check), "BAD_ARGUMENT")
        refused(lambda: rpc(apply, instance=target, checkId=check, previewId=pid), "BAD_ARGUMENT")
        refused(lambda: command("get", "--check-id", check), "BAD_ARGUMENT")
        refused(lambda: command("get", "osc_1_level", "--check-id", check, *choice["cliArgs"]), "BAD_ARGUMENT")
        assert "checkId" not in mcp._session_tool(get, True)["inputSchema"]["properties"]
        assert "checkId" in mcp._session_tool(get, False)["inputSchema"]["properties"]
        live[b]["capabilities"].pop("parameterReadback")
        print("PASS read-only checks on the original instrument and older Bridge collaboration")
        live[b]["capabilities"].pop("applyParameterPreview")
        print("PASS guarded preview targeting, no payload override or unsupported fallback")
        edited(lambda: rpc(instance=target, presetEdit=True), new)
        edited(lambda: command("setmany", "--preset-edit", "osc_1_level=.42", *choice["cliArgs"]), new)
        edited(lambda: rpc(instance=target), new)
        assert commands[-3:] == ["setPresetParameters", "setPresetParameters", "setManyStrict"]
        live[b]["capabilities"].pop("presetEdit")
        live[b]["capabilities"].pop("parameterPreview")
        print("PASS preset edit capability, read-only preview and independent legacy path")
        def rack(spec, identity):
            return rpc("modules", instance=spec, instanceId=identity, action="remove", moduleId=1)
        edited(lambda: rack(port, "B"), new)
        edited(lambda: rack(target, "B"), new)
        refused(lambda: rack(target, "A"), "BAD_ARGUMENT")
        edited(lambda: command("modules", "remove", "--module-id", "1", *choice["cliArgs"]), new)
        print("PASS rack with separate ID and matching editTarget")
        refused(rpc)
        refused(lambda: command(*cmd, "--index", "0"))
        with patch.dict(os.environ, ERRA_SYNTH_PORT=str(b)):
            refused(rpc)
            refused(lambda: command(*cmd))
            edited(lambda: command(*cmd, "--instance-id", "B"), new)
        card(b, 4001, "B", 20)
        rpc("list_instances", no_current=True)
        refused(rpc)
        assert not any(x["current"] for x in rpc("list_instances")["instances"])
        barrier = threading.Barrier(2)

        def overlap(args):
            barrier.wait(timeout=5)
            return mcp.tool_set_parameters(args)

        n = len(writes)
        with patch.dict(mcp.TOOLS_BY_NAME["set_parameters"], handler=overlap), ThreadPoolExecutor(2) as pool:
            list(pool.map(lambda t: rpc(instance=t), ("port:47001@A", target)))
        assert sorted(writes[n:]) == [old, new]
        live[b]["instanceId"] = "C"
        for fn in (lambda: rpc(instance=target),
                   lambda: session("B"), lambda: command(*cmd, "--port", str(b), "--instance-id", "B")):
            refused(fn, "STALE_INSTANCE")
        listing = rpc("list_instances")
        refused(lambda: rpc(instance=port))
        refused(lambda: command(*cmd, "--port", str(b)))
        refused(lambda: command(*cmd, "--index", "1", "--instance-id", "B"), "STALE_INSTANCE")
        fresh = next(x["editTarget"] for x in listing["instances"] if x["port"] == b)
        edited(lambda: rpc(instance=fresh), (b, "C"))
        mcp.reset_client()
        refused(lambda: rpc(instance=port))
        refused(lambda: rack(port, "B"), "STALE_INSTANCE")
        refused(lambda: command(*cmd, "--index", "1"))
        refused(lambda: rpc(instance=target), "STALE_INSTANCE")
        edited(lambda: session("C"), (b, "C"))
        print("PASS reused port, reset, stale IDs and refreshed session")
        edited(lambda: rpc(instance=fresh), (b, "C"))
        del live[b]
        refused(rpc, "STALE_INSTANCE")
        mcp.reset_client()
        live[a]["instanceId"] = None
        assert rpc("list_instances")["state"] == "legacy"
        assert command("info")[0] == 0
        refused(rpc, "UNSUPPORTED")
        refused(lambda: command(*cmd), "UNSUPPORTED")
        legacy, = refused(lambda: command(*cmd, "--port", str(a)))["instances"]
        assert not legacy["editTarget"] and "cliArgs" not in legacy
        print("PASS legacy read-only")
        live[a]["instanceId"] = "A"
        card(b, 9020, "X", 7, "effect")
        mcp.reset_client()
        refused(lambda: rpc(instance="pid:9020"))
        refused(lambda: command(*cmd, "--pid", "9020"))
        refused(rpc)
        edited(lambda: rpc(instance="port:47001@A"), old)
        live[b] = es.ErraSynthError("timeout", "TIMEOUT")
        refused(rpc)
        refused(lambda: command(*cmd))
        del live[b]
        mcp.reset_client()
        broken = folder / "bad.json"
        broken.write_text("{")
        refused(rpc)
        broken.unlink()
        mcp.reset_client()
        edited(rpc, old)
        print("PASS isolated CLI, session and MCP selection", len(writes), "simulated edits")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp, patch("socket.socket", side_effect=AssertionError("network")):
        check(Path(tmp))
