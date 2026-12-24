"""Run with a Windows ErraAgentProbe.exe path and cbor2 + zstandard.

Build minimal synthetic Serum 2 module maps. Only a private probe receives
imports, never a discovered instance or a preset in the user's library.
"""
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import cbor2
import zstandard

from agent_draft import profile_env
from errasynth_client import Client


def fixture(path, first, second):
    wp = {"kParamWarp": .8, "kParamWarp2": .6}
    if first:
        wp["kParamWarpMenu"] = first
    if second:
        wp["kParamWarpMenu2"] = second
    data = {"Oscillator0": {"plainParams": "default", "WTOsc0": {"plainParams": wp}}}
    for i, dest in enumerate(("kParamWarp", "kParamWarp2")):
        data["ModSlot" + str(i)] = {
            "source": [6 + i, 0], "destModuleTypeString": "WTOsc", "destModuleID": 0,
            "destModuleParamName": dest, "plainParams": {"kParamAmount": 40 + i * 20}}
    write_fixture(path, data)


def write_fixture(path, data):
    payload = cbor2.dumps(data)
    path.write_bytes(b"XferJson\0" + struct.pack("<Q", 2) + b"{}" + struct.pack("<II", len(payload), 2)
                     + zstandard.ZstdCompressor().compress(payload))


def check(c, root):
    for i, (first, second, kind, amount, source, depth) in enumerate([
            ("kSync", "kPWM", 1, .8, "lfo_1", .4),
            (None, "kPWM", 6, .6, "lfo_2", .6),
            ("kDistTube", "kQuantize", 3, .6, "lfo_2", .6),
            ("kBendNeg", None, 5, .1, "lfo_1", -.2),
            ("kBendPos", None, 5, .9, "lfo_1", .2),
            ("kBendPosNeg", None, 5, .8, "lfo_1", .4),
            (None, "kASYMNeg", 4, .2, "lfo_2", -.3),
            ("kDistTube", "kEvenOdd", 0, None, None, None)]):
        path = root / f"warp-{i}.SerumPreset"
        fixture(path, first, second)
        result = c.import_preset(str(path))
        assert result["imported"], result
        target = "osc_1_distortion_amount"
        values = c.get_many(["osc_1_distortion_type", target])
        assert values["osc_1_distortion_type"] == kind, (i, values)
        routes = [m for m in c.mod_list() if m["destination"] == target]
        if source is None:
            assert not routes, routes
            continue
        assert abs(values[target] - amount) < 1e-6, (i, values)
        assert len(routes) == 1 and routes[0]["source"] == source, (i, routes)
        assert abs(routes[0]["amount"] - depth) < 1e-6, (i, routes)
    print("PASS eight Serum 2 warp imports, amounts, ownership and signed modulation")


def check_cycles(c, root):
    # A and B mean "first/second other oscillator", not absolute indices.
    a, b = "kFM_OSC", "kFM_OSC2"
    for i, (warps, depths, driven, want) in enumerate([
            ((a, a, None), (.5, 0, 0), (), [7, 0, 0]),
            ((a, a, None), (.5, 0, 0), (1,), [0, 7, 0]),
            ((b, a, "kRM_OSC2"), (.3, .3, .3), (0, 1, 2), [8, 7, 0]),
            ((a, b, "kRM_OSC2"), (0, .2, .7), (1,), [7, 8, 0]),
            ((a, b, None), (.3, .3, 0), (), [7, 8, 0]),
            (("kFM_NOISE", a, b), (.3, .3, .3), (), [9, 7, 8])]):
        data = {}
        for n, mode in enumerate(warps):
            wp = {"kParamWarpMenu": mode, "kParamWarp": depths[n]} if mode else {}
            data[f"Oscillator{n}"] = {"plainParams": {"kParamEnable": True, "kParamVolume": .5},
                                      f"WTOsc{n}": {"plainParams": wp}}
        for n in driven:
            data[f"ModSlot{n}"] = {
                "source": [6 + n, 0], "destModuleTypeString": "WTOsc", "destModuleID": n,
                "destModuleParamName": "kParamWarp", "plainParams": {"kParamAmount": 20}}
        path = root / f"cycle-{i}.SerumPreset"
        write_fixture(path, data)
        result = c.import_preset(str(path))
        assert result["imported"], result
        keys = [f"osc_{n}_distortion_type" for n in (1, 2, 3)]
        values = c.get_many(keys)
        assert [values[k] for k in keys] == want, (i, values)
        assert sum("FM/RM cycle" in s for s in result["notes"]) == (i < 4), (i, result["notes"])
        assert {m["destination"] for m in c.mod_list()} == {
            f"osc_{n+1}_distortion_amount" for n in driven if want[n]}, i
        if i < 4:
            stats = c.analyze(note=36, seconds=.6, isolated=True)
            assert stats["peak"] > 1e-5, (i, stats)
    print("PASS two- and three-oscillator cycles, dependent carrier, modulation ownership and acyclic chains")


def check_gain(c, root):
    """Check omitted values, explicit overrides, and parallel effect boundaries."""
    keys = ["volume", "osc_1_level", "compressor_on", "compressor_low_upper_threshold",
            "compressor_low_upper_ratio", "compressor_low_gain", "compressor_band_gain",
            "compressor_high_gain", "compressor_mix"]
    counter = 0

    def load(comp, master=None, volume=None, sends=None, returns=None):
        nonlocal counter
        counter += 1
        settings = dict(returns or {})
        if master is not None:
            settings["kParamMasterVolume"] = master
        data = {"Global0": {"plainParams": settings or "default"},
                "Oscillator0": {"plainParams": {"kParamVolume": volume} if volume is not None else "default"},
                "RoutingSlot0": {"plainParams": sends or "default"},
                "FXRack0": {"FX": [{"type": 5, "FXComp": {"plainParams": comp or "default"}}]}}
        path = root / f"gain-{counter}.SerumPreset"
        write_fixture(path, data)
        info = c.import_preset(str(path))
        assert info["imported"], info
        return c.get_many(keys), info["notes"]

    for multiband in [0, 1]:
        base = {"kParamMultiband": multiband}
        missing, _ = load(base)
        explicit, _ = load(dict(base, kParamThresh=.5, kParamRatio=4, kParamLevelOut=.5), master=.25)
        assert missing == explicit and missing["compressor_on"] == 1
        assert missing["compressor_low_upper_ratio"] == .75
        assert missing["osc_1_level"] == .75
        other, _ = load(dict(base, kParamThresh=.25, kParamRatio=2), master=.7)
        assert other["compressor_low_upper_ratio"] == .5
        assert other["compressor_low_upper_threshold"] > missing["compressor_low_upper_threshold"]
        assert abs(math.sqrt(other["volume"]) - math.sqrt(missing["volume"]) - 20 * math.log10(.7/.25)) < 1e-4
        trim, _ = load(dict(base, kParamLevelOut=.25))
        for band in ("low", "band", "high"):
            key = f"compressor_{band}_gain"
            assert abs(trim[key] - missing[key] - 40 * math.log10(.5)) < 1e-4
        parallel, notes = load(dict(base, kParamLevelOut=.25, kParamWet=50))
        assert parallel["compressor_mix"] == .5 and parallel["compressor_low_gain"] == missing["compressor_low_gain"]
        assert any("output LEVEL dropped" in s for s in notes)
        muted, notes = load(dict(base, kParamLevelOut=0))
        assert muted["compressor_low_gain"] == -30 and any("gain limited" in s for s in notes)

    knobs, _ = load({}, volume=.25)
    assert abs(knobs["osc_1_level"] - .5) < 1e-6
    assert -12.3 < knobs["compressor_low_upper_threshold"] < -11.9, knobs
    multi, _ = load({"kParamMultiband": 1})
    assert -21.3 < multi["compressor_low_upper_threshold"] < -20.9, multi
    sends = {"kParamFXBus1Level": 100, "kParamFXBus2Level": 60}
    knobs, _ = load({}, volume=0, sends=sends)
    assert abs(knobs["osc_1_level"] - math.sqrt(.5)) < 1e-6
    knobs, _ = load({}, volume=0, sends=sends, returns={"kParamFXBus1Vol": .04, "kParamFXBus2Vol": 1})
    assert abs(knobs["osc_1_level"] - .6) < 1e-6
    knobs, _ = load({}, volume=0, sends=sends, returns={"kParamFXBus1Vol": 0, "kParamFXBus2Vol": 0})
    assert knobs["osc_1_level"] == 0
    print("PASS", counter, "Serum 2 gain checks for sparse state, trims and bus levels")


def check_ownership(c, root):
    def route(osc, source, aux, amount):
        return {"source": [source, aux], "destModuleTypeString": "Oscillator",
                "destModuleID": osc, "destModuleParamName": "kParamVolume",
                "plainParams": {"kParamAmount": amount}}

    def load(data):
        path = root / "ownership.SerumPreset"
        write_fixture(path, data)
        info = c.import_preset(str(path))
        assert info["imported"], info
        return c.mod_list(), info["notes"]

    for enabled in (True, False):
        routes, notes = load({"Oscillator2": {"plainParams": {"kParamEnable": enabled}},
                              "Oscillator4": {"plainParams": {"kParamEnable": True}},
                              "ModSlot0": route(2, 6, 0, 60), "ModSlot1": route(4, 7, 0, 30)})
        assert any("does not own oscillator 3" in note for note in notes)
        assert len(routes) == 1 and routes[0]["destination"] == "osc_3_level", routes
        assert routes[0]["source"] == ("lfo_1" if enabled else "lfo_2")

    for macro, value, want in [(4, 25, -.2), (5, 0, 0), (6, 50, -.4), (7, 100, -.8)]:
        routes, notes = load({f"Macro{macro}": {"plainParams": {"kParamValue": value}},
                              "ModSlot0": route(0, 6, 25 + macro, -80)})
        assert any("frozen at" in note for note in notes)
        if want == 0:
            assert not routes, routes
        else:
            assert len(routes) == 1 and abs(routes[0]["amount"] - want) < 1e-6, routes
    routes, _ = load({"ModSlot0": route(0, 6, 25, 80)})
    assert len(routes) == 2 and routes[1]["destination"] == "modulation_1_amount", routes
    print("PASS C/Sub slot ownership, saved auxiliary macros 5-8 and live macro 1")
    for source, aux, amount, expected in [(16, 0, 100, 0), (16, 0, 42, .5),
                                           (16, 25, 100, .5), (3, 0, 100, .5)]:
        routes, notes = load({"Oscillator0": {"plainParams": {"kParamVolume": 0, "kParamType": "kOsc_Sample"}},
                              "RoutingSlot0": {"plainParams": {"kParamFXBus1Level": 100}},
                              "Global0": {"plainParams": {"kParamFXBus1Vol": .25}},
                              "ModSlot0": route(0, source, aux, amount)})
        assert abs(c.get_many(["osc_1_level"])["osc_1_level"] - expected) < 1e-6
        assert any("Sample engine" in note for note in notes)
        assert routes and routes[0]["destination"] == "osc_1_level"
    print("PASS full velocity gate and partial, auxiliary and envelope send fallbacks")


def main(exe):
    with tempfile.TemporaryDirectory(prefix="ErraWarp-") as folder:
        root = Path(folder)
        env = profile_env(root)
        env.pop("ERRA_DRAFT_PROFILE")
        p = subprocess.Popen([Path(exe).resolve(), "--workflow"], cwd=root, env=env,
                             stdout=subprocess.PIPE, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            port = int(p.stdout.readline().split()[-1])
            card = root / f"AppData/Roaming/ErraSynth/instances/{p.pid}.json"
            client = Client(port, token=json.loads(card.read_bytes())["token"])
            if client.hello()["pid"] != p.pid:
                raise RuntimeError("Wrong probe")
            check(client, root)
            check_cycles(client, root)
            check_gain(client, root)
            check_ownership(client, root)
        finally:
            if p.poll() is None:
                p.terminate()
            p.wait(timeout=10)


if __name__ == "__main__":
    main(sys.argv[1])
