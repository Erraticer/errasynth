"""Exercise a disposable pair of ErraAgentProbe instances and the packaged Agent Bridge."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
import time

import errasynth_client as es


def check_wav(report):
    """Read float WAV payloads independently of the plugin's analyser."""
    import math
    import struct
    from array import array

    def read(key):
        blob = Path(report["wav"][key]).read_bytes()
        assert blob[:4] == b"RIFF" and blob[8:12] == b"WAVE"
        i = 12
        fmt = None
        while i + 8 <= len(blob):
            tag, size = struct.unpack_from("<4sI", blob, i)
            chunk = blob[i+8:i+8+size]
            if tag == b"fmt ":
                fmt = struct.unpack_from("<HHIIHH", chunk)
            if tag == b"data":
                assert fmt and fmt[:3] == (3, 2, report["sampleRate"]) and fmt[-1] == 32
                data = array("f", chunk)
                if sys.byteorder != "little":
                    data.byteswap()
                assert len(data) == 2 * report["frames"]
                return data
            i += 8 + size + size % 2
        raise AssertionError("missing PCM data")

    def rms(data):
        return math.sqrt(sum(v*v for v in data) / len(data))

    dry, wet = read("dry"), read("wet")
    for key, data in (("dry", dry), ("wet", wet)):
        assert abs(rms(data) - report[key]["rms"]) < 1e-7
        assert abs(max(map(abs, data)) - report[key]["peak"]) < 1e-7
    diff = math.sqrt(sum((a-b)**2 for a,b in zip(dry, wet)) / len(dry))
    assert abs(diff - report["delta"]["rms"]) < 1e-7
    for key in ("matchedDry", "matchedWet"):
        data = read(key)
        assert abs(rms(data) - report["wav"]["matchedRms"]) < 1e-7
        assert max(map(abs, data)) <= .500001
    print("PASS rendered WAV, peak and difference RMS, matched pair", report["input"],
          report["sampleRate"], report["wav"]["matchedRms"])


def run(probe, example):
    bridge = probe.parent / "AgentBridge" / "ErraSynthBridge.exe"
    assert bridge.is_file()
    with tempfile.TemporaryDirectory(prefix="module-test-") as tmp:
        content = Path(tmp)
        library = content / "Modules"
        # Also exercise an incomplete pair and a same-name user override.
        good = example or Path(__file__).resolve().parents[1] / "faust/out/lofi_tape"
        for name in ("test_fx", "glitch_crush", "incomplete", "broken"):
            folder = library / name
            folder.mkdir(parents=True)
            shutil.copyfile(good / (good.name + ".wasm"), folder / (name + ".wasm"))
            if name != "incomplete":
                shutil.copyfile(good / (good.name + ".json"), folder / (name + ".json"))
        (library / "broken/broken.wasm").write_bytes(b"invalid test fixture")
        env = dict(os.environ, ERRA_SYNTH_CONTENT_DIR=str(content), ERRASYNTH_HEARING="0",
                   ERRASYNTH_PROFILE="sound", ERRA_SYNTH_SETTINGS_DIR=str(content / "settings"),
                   ERRA_AI_SESSION_DIR=str(content / "ai"))
        process = sp.Popen([probe, "--pair"], stdout=sp.PIPE, text=True, env=env)
        try:
            server = sp.Popen([bridge], stdin=sp.PIPE, stdout=sp.PIPE, encoding="utf8", env=env)
            try:
                check(process, server, bridge, env)
            finally:
                server.stdin.close()
                server.wait(timeout=10)
        finally:
            process.terminate()
            process.wait(timeout=10)


def check(process, server, bridge, env):
    tag, port, second = process.stdout.readline().split()
    assert tag == "PAIR" and port != second
    c, other = es.Client(int(port)), es.Client(int(second))
    assert c.hello()["pid"] == other.hello()["pid"] == process.pid
    identity = c.hello()["instanceId"]
    target = "port:" + port
    session = [bridge, "--session", port, identity]
    cli = [sys.executable, "-B", Path(__file__).with_name("errasynth.py"), "modules", "--port", port]

    def invoke(args, data=None):
        result = sp.run(args, env=env, input=json.dumps(data) if data else "",
                        encoding="utf8", capture_output=True, timeout=25)
        assert result.returncode == 0, (result.stdout[:400], result.stderr[:400])
        return json.loads(result.stdout)

    def rpc(method, **params):
        server.stdin.write(json.dumps(dict(jsonrpc="2.0", id=1, method=method, params=params)) + "\n")
        server.stdin.flush()
        return json.loads(server.stdout.readline())["result"]

    def tool(error=None, **kwargs):
        response = rpc("tools/call", name="modules", arguments=dict(instance=target, **kwargs))
        if error:
            assert response["isError"] and response["structuredContent"]["code"] == error, response
            return
        assert not response["isError"], response
        return json.loads(response["content"][0]["text"])

    def write(action, error=None, **kwargs):
        return tool(error, action=action, instanceId=identity, **kwargs)

    def settled(count):
        for _ in range(100):
            rack = c.modules()["rack"]
            if len(rack) == count and all(row["state"] == "active" for row in rack):
                return rack
            time.sleep(.02)
        raise AssertionError(rack)

    rpc("initialize")
    names = {t["name"] for t in rpc("tools/list")["tools"]}
    assert "modules" in names and "listen" not in names
    first = tool()
    assert first["instanceId"] == identity and first["rack"] == []
    assert "user:incomplete" not in first["available"]
    assert "user:test_fx" in first["available"] and "user:glitch_crush" in first["available"]
    discovery = invoke([bridge, "--discover"])
    assert any(i["instanceId"] == identity and i["capabilities"]["moduleRack"] for i in discovery["instances"])
    start = invoke(session)
    assert "modules" in start["tools"] and start["patch"]["capabilities"]["moduleRack"]
    assert invoke(session + ["modules"]) == first
    assert invoke(cli) == first
    print("PASS packaged session, MCP without hearing and CLI agree", first["available"])
    tool("BAD_ARGUMENT", action="load", key="user:test_fx")
    tool("STALE_INSTANCE", action="load", key="user:test_fx", instanceId=other.hello()["instanceId"])
    write("load", "MODULE_NOT_FOUND", key="user:../test_fx")
    write("load", "MODULE_LOAD_FAILED", key="user:broken")
    write("load", "BAD_ARGUMENT", key="user:test_fx", path="not accepted")
    for fields in (dict(action="load", key="user:test_fx"),
                   dict(action="load", key="user:test_fx", expectedInstanceId=identity, path="test")):
        assert es.Client(int(port)).raw(dict(cmd="modules", **fields))["code"] == "BAD_ARGUMENT"
    assert tool()["rack"] == other.modules()["rack"] == []
    print("PASS stale instance, unpinned writes, invalid key, bad pair and arbitrary path refused")

    loaded = invoke(session + ["modules", "--stdin"], {"action":"load", "key":"user:test_fx"})
    mid = loaded["moduleId"]
    row, = settled(1)
    assert row["moduleId"] == mid and row["key"] == "user:test_fx"
    param = next(p for p in row["parameters"] if p["writable"] and "lane" in p and p["label"] == "drive")
    address, lane = param["address"], param["lane"]
    args = dict(moduleId=mid, address=address)
    value = 6.5 if address.endswith("/drive") and param["max"] >= 6.5 else param["max"]
    if value == param["base"]:
        value = param["min"]

    def base(item):
        return next(p["base"] for p in item["parameters"] if p["address"] == address)

    for invalid in (param["max"] + 1, True, "1"):
        write("set", "BAD_ARGUMENT", value=invalid, **args)
    write("set", "BAD_ARGUMENT", moduleId=mid, address="/missing", value=0)
    assert base(settled(1)[0]) == param["base"]
    changed = invoke(cli + ["set", "--instance-id", identity, "--module-id", str(mid),
                            "--address", address, "--value", str(value)])
    assert abs(base(changed["rack"][0]) - value) < 1e-4
    assert abs(base(settled(1)[0]) - value) < 1e-4
    assert c.undo()["changed"] and abs(base(settled(1)[0]) - param["base"]) < 1e-4
    assert c.undo("redo")["changed"] and abs(base(settled(1)[0]) - value) < 1e-4
    print("PASS native units, validation and undo/redo", address, value)

    assert start["patch"]["capabilities"]["moduleMeasure"]
    row, = settled(1)
    mid = row["moduleId"]
    control = next(p for p in row["parameters"] if p["label"] == "mix")
    for invalid in ({"input":"mic"}, {"input":"noise", "note":60},
                    {"input":"note", "velocityMidi":0}, {"wavDir":"."}):
        write("measure", "BAD_ARGUMENT", moduleId=mid, **invalid)
    write("set", moduleId=mid, address=control["address"], value=0)
    straight = invoke(cli + ["measure", "--instance-id", identity, "--module-id", str(mid)])
    assert straight["delta"]["sampleIdentical"] and "wav" not in straight
    write("set", moduleId=mid, address=control["address"], value=1)
    # The prior knob gesture commits 150 ms after the last change.
    time.sleep(.35)
    history = c.undo("info")
    unchanged = settled(1)[0]
    before = write("measure", moduleId=mid, input="tone")
    assert before["delta"]["peak"] > 1e-4
    assert len(before["wet"]["harmonics"]["h2ToH8Dbc"]) == 7
    assert before["step"]["loudGainDb"] is not None
    noise = write("measure", moduleId=mid, input="noise")
    assert len(noise["bandLevelChangeDb"]) == 8 and "wav" not in noise
    content = Path(env["ERRA_SYNTH_CONTENT_DIR"])
    fixture = content / "Modules/test_fx/test_fx.wasm"
    original = fixture.read_bytes()
    try:
        fixture.write_bytes(b"changed after load")
        assert write("measure", moduleId=mid, input="tone")["delta"] == before["delta"]
    finally:
        fixture.write_bytes(original)
    dest = content / "A B 试听"
    dest.mkdir()
    pair = invoke(session + ["modules", "--stdin"], {
        "action":"measure", "moduleId":mid, "input":"note", "note":48,
        "velocityMidi":96, "wavDir":str(dest)})
    assert pair["note"] == 48 and pair["velocityMidi"] == 96
    assert pair["frames"] == pair["sampleRate"] * 2
    check_wav(pair)
    assert len(list(dest.glob("*.wav"))) == 4
    time.sleep(.35)
    after = c.undo("info")
    assert after == history, (history, after)
    assert [p["base"] for p in unchanged["parameters"]] == [p["base"] for p in settled(1)[0]["parameters"]]
    print("PASS captured program, dry null, tone harmonics, noise bands, isolated note, undo untouched")

    row, = settled(1)
    mid = row["moduleId"]
    c.mod_connect("lfo_1", lane, amount=.13)
    assert any(x["destination"] == lane for x in c.mod_list())
    key = "factory:glitch_crush" if "factory:glitch_crush" in first["available"] else "user:glitch_crush"
    two = write("load", key=key)["moduleId"]
    if key.startswith("factory:"):
        assert settled(2)[1]["name"] != row["name"] and settled(2)[1]["key"] == key
    write("move", "BAD_ARGUMENT", moduleId=mid, position=3)
    write("move", moduleId=mid, position=2)
    a, b = settled(2)
    assert a["moduleId"] == two and b["moduleId"] == mid and row["slot"] == b["slot"]
    assert abs(base(b) - value) < 1e-4 and b["position"] == 2
    write("set", moduleId=mid, address=address, value=param["base"])
    assert abs(base(settled(2)[1]) - param["base"]) < 1e-4
    print("PASS move preserves slot, address and modulated base")
    reply = write("remove", moduleId=mid)
    assert reply["rack"][1]["state"] == "removing"
    write("remove", "STALE_MODULE", moduleId=mid)
    write("measure", "STALE_MODULE", moduleId=mid)
    assert settled(1)[0]["moduleId"] == two
    assert not any(x["destination"] == lane for x in c.mod_list())
    assert c.undo()["changed"] and len(settled(2)) == 2
    assert any(x["destination"] == lane for x in c.mod_list())
    assert c.undo("redo")["changed"] and len(settled(1)) == 1
    assert not other.modules()["rack"]
    print("PASS async removal, route cleanup, undo restores route and no changes on sibling")
    for _ in range(9):
        mid = write("load", key="user:test_fx")["moduleId"]
        settled(2)
        write("remove", moduleId=mid)
        settled(1)
    print("PASS headless reuse beyond eight slots")
    if "factory:duck_shape" in first["available"]:
        duck = write("load", key="factory:duck_shape")["moduleId"]
        params = {p["label"]:p for p in settled(2)[1]["parameters"]}
        tempo, bypass = params["tempo"], params["bypass"]
        assert not tempo["writable"] and "lane" not in tempo
        write("set", "BAD_ARGUMENT", moduleId=duck, address=tempo["address"], value=120)
        write("set", "BAD_ARGUMENT", moduleId=duck, address=bypass["address"], value=.5)
        write("set", moduleId=duck, address=bypass["address"], value=1)
        result = settled(2)[1]["parameters"]
        assert next(p["base"] for p in result if p["label"] == "bypass") == 1
        assert write("measure", moduleId=duck, input="noise")["delta"]["sampleIdentical"]
        print("PASS host tempo read-only and binary bypass null")
    while len(c.modules()["rack"]) < 8:
        write("load", key="user:test_fx")
    before = [(m["slot"], m["moduleId"]) for m in settled(8)]
    write("load", "MODULE_LOAD_FAILED", key="user:test_fx")
    assert before == [(m["slot"], m["moduleId"]) for m in settled(8)]
    assert len(set(slot for slot, _ in before)) == 8
    print("PASS ninth module refused without replacing any slot")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe", type=Path)
    parser.add_argument("--example", type=Path)
    opts = parser.parse_args()
    run(opts.probe.resolve(), opts.example)
