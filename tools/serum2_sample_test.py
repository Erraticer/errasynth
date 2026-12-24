"""Regression checks for Serum 2 sample banks using a local, short noise clip.

Usage: python tools/serum2_sample_test.py ErraAgentProbe.exe noise.wav
All test assets, profiles and saved state stay inside a temporary directory.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from agent_draft import profile_env
from errasynth_client import Client
from serum2_warp_test import write_fixture


def check(c, root, ext):
    def load(osc, extra=None):
        path = root / "sampler.SerumPreset"
        write_fixture(path, {"Oscillator0": osc, **(extra or {})})
        info = c.import_preset(str(path))
        assert info["imported"], info
        return info["notes"]

    def zones():
        return c.sample(action="zones")["zones"]

    def roundtrip(name):
        path = root / "content" / (name + ".errasynth")
        before = zones()
        c.save_preset(str(path))
        assert path.exists()
        load({"plainParams": "default"})
        assert c.import_preset(str(path))["imported"]
        assert zones() == before, (before, zones())

    def level(source, target):
        return {"source": [source, 0], "destModuleTypeString": "Oscillator", "destModuleID": target,
                "destModuleParamName": "kParamVolume", "plainParams": {"kParamAmount": 50}}

    sample = {"plainParams": {"kParamType": "kOsc_Sample", "kParamVolume": 0},
              "SampleOsc0": {"samplePathRelative": "Clip A" + ext, "baseNote": 63}}
    load(sample, {"ModSlot0": level(6, 0), "ModSlot1": level(7, 3), "ModSlot2": level(29, 0),
                  "Macro4": {"plainParams": {"kParamValue": 60}}})
    z = zones()
    assert len(z) == 1 and z[0]["root"] == 63 and z[0]["name"] == "Clip A" and z[0]["length"] > 0, z
    knobs = c.get_many(["osc_1_on", "sample_on", "sample_loop", "sample_keytrack", "sample_level"])
    assert knobs["osc_1_on"] == knobs["sample_loop"] == 0 and knobs["sample_on"] == knobs["sample_keytrack"] == 1
    assert abs(knobs["sample_level"] - .3) < 1e-5
    assert [m["source"] for m in c.mod_list() if m["destination"] == "sample_level"] == ["lfo_1"]
    roundtrip("single")
    print("PASS single PCM name, root, gain, exclusive modulation, save and reload")

    block = {"sfzPathRelative": "Factory/Pair.sfz"}
    multi = {"plainParams": {"kParamType": "kOsc_MultiSample", "kParamOctave": -1}, "MultiSampleOsc0": block}
    # Missing files outside the chosen velocity and round-robin layers must not be read.
    block["embedded_sfz"] = (
        "// map\n<group> volume=-6\n"
        "<region> hivel=50 sample=quiet.wav\n"
        "<region> seq_position=2 sample=alternate.wav\n"
        "<region> hikey=47 lovel=51 pitch_keycenter=40 sample=Layer A" + ext + "\n"
        "<region> lokey=48 pitch_keycenter=67 sample=Layer B" + ext + "\n")
    load(multi)
    z = zones()
    assert [(v["name"], v["low"], v["high"], v["root"]) for v in z] == [
        ("Layer A", 12, 59, 40), ("Layer B", 60, 127, 67)], z
    assert all(abs(v["gain"] - 10**(-6 / 20)) < 1e-5 for v in z)
    assert c.get_many(["sample_transpose"])["sample_transpose"] == -12
    roundtrip("multi")
    print("PASS SFZ range, pitch, gain, velocity, round robin, save and reload")

    for bad in ["missing.wav", "../../../outside" + ext, "not-audio.wav"]:
        block["embedded_sfz"] = ("<region> hikey=50 sample=Layer A" + ext +
                                 "\n<region> lokey=51 sample=" + bad)
        notes = load(multi)
        assert any("wavetable approximation" in n for n in notes), notes
        assert c.get_many(["sample_on", "osc_1_on"]) == {"sample_on": 0, "osc_1_on": 1}
    print("PASS missing, outside library and undecodable samples retain the fallback")

    # Reusing PCM must not copy the first region's key, edit, gain or root.
    block["embedded_sfz"] = (
        "<region> hikey=59 pitch_keycenter=40 volume=-6 offset=1 end=4 sample=Layer A" + ext +
        "\n<region> lokey=60 pitch_keycenter=67 sample=Layer A" + ext)
    load(multi)
    regions = zones()
    assert [v["root"] for v in regions] == [40, 67] and regions[1]["gain"] == 1, regions
    path = root / "content" / "shared.vital"
    c.save_preset(str(path))
    first, second = json.loads(path.read_bytes())["settings"]["sample"]["zones"]
    assert first["samples"] == second["samples"] and first.get("samples_stereo") == second.get("samples_stereo")
    assert first.get("edit") != second.get("edit"), "shared PCM inherited trim"
    roundtrip("shared")
    print("PASS shared PCM, independent region edits, save and reload")

    # Use sparse, silent WAV containers to exercise bounds before PCM decoding.
    # The repeated file must count once per region in the engine's decoded budget.
    trial = os.environ.get("ERRA_SYNTH_EXPERIMENTAL_BANKS") == "1"
    wide = lambda count: "\n".join(f"<region> key={k} sample=wide.wav" for k in range(36, 36 + count))
    for seq, reason in [
        ("<region> sample=long.wav", "sample exceeds 1764000 frames"),
        ("<region> offset=10 end=2 sample=Layer A" + ext, "empty sample range"),
        (wide(4 if trial else 3), "sample bank exceeds 256 MiB playback budget at zone 4"
         if trial else "sample bank exceeds 8388608 channel samples at zone 3"),
    ]:
        block["embedded_sfz"] = seq
        notes = load(multi)
        assert any(reason in n for n in notes), notes
        assert c.get("sample_on") == 0 and c.get("osc_1_on") == 1
    print("PASS single file limit, invalid trim, repeated stereo budget and atomic fallback")

    if trial:
        block["embedded_sfz"] = wide(3)
        notes = load(multi)
        assert len(zones()) == 3 and all(v["length"] == 1500000 for v in zones())
        assert any("experimental whole sample bank" in n for n in notes)
        assert not any("bank exceeds" in n for n in notes)
        roundtrip("expanded")
        # A smaller valid layer already won under the old rules. Keep it.
        backup = {"plainParams": {"kParamType": "kOsc_Sample", "kParamEnable": 1},
                  "SampleOsc1": {"samplePathRelative": "Clip A" + ext, "baseNote": 63}}
        notes = load(multi, {"Oscillator1": backup})
        assert len(zones()) == 1 and zones()[0]["name"] == "Clip A", notes
        assert not any("experimental whole" in n for n in notes)
        # Rechecking all later regions must reject a missing final file.
        block["embedded_sfz"] = wide(3) + "\n<region> key=39 sample=absent.wav"
        notes = load(multi)
        assert any("unavailable sample" in n for n in notes) and c.get("sample_on") == 0, notes
        print("PASS whole-bank retry, roundtrip, legacy ownership and missing last zone")

    # A missing instrument can leave every source gated exclusively by macros 5-8.
    multi["plainParams"]["kParamVolume"] = 0
    load(multi, {"ModSlot0": level(30, 0), "Macro5": {"plainParams": {"kParamValue": 80}}})
    assert abs(c.get_many(["osc_1_level"])["osc_1_level"] - .4) < 1e-5
    load(multi, {"ModSlot0": level(30, 0), "Macro5": {"plainParams": {"kParamValue": 80}},
                 "ModSlot1": level(6, 0)})
    assert c.get_many(["osc_1_level"])["osc_1_level"] == 0
    print("PASS macro-only fallback opens the voice and leaves live gates alone")


def main(exe, clip):
    ext = clip.suffix
    # The bridge refuses preset writes in AppData, including the default TEMP.
    with tempfile.TemporaryDirectory(prefix="ErraSample-", dir=Path.cwd()) as tmp:
        root = Path(tmp)
        library = root / "Library"
        samples = library / "Samples"
        bank = library / "Multisamples/Factory"
        samples.mkdir(parents=True)
        (library / "Tables").mkdir()
        bank.mkdir(parents=True)
        for folder, name in [(root, "outside"), (samples, "Clip A"), (bank, "Layer A"), (bank, "Layer B")]:
            shutil.copyfile(clip, folder / (name + ext))
        (bank / "not-audio.wav").write_bytes(b"invalid")
        import struct
        for filename, frames in [("long.wav", 1764001), ("wide.wav", 1500000)]:
            size = frames * 4
            with (bank / filename).open("wb") as stream:
                stream.write(struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", size + 36, b"WAVE", b"fmt ",
                                         16, 1, 2, 44100, 176400, 4, 16, b"data", size))
                stream.truncate(44 + size)
        env = profile_env(root)
        env["ERRA_SYNTH_EXPERIMENTAL_BANKS"] = os.environ.get("ERRA_SYNTH_EXPERIMENTAL_BANKS", "0")
        env.pop("ERRA_DRAFT_PROFILE")
        env["ERRA_SYNTH_SERUM2_DIR"] = str(library)
        p = subprocess.Popen([Path(exe).resolve(), "--workflow"], env=env, cwd=root,
                             stdout=subprocess.PIPE, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            port = int(p.stdout.readline().split()[-1])
            card = root / f"AppData/Roaming/ErraSynth/instances/{p.pid}.json"
            c = Client(port, token=json.loads(card.read_bytes())["token"])
            assert c.hello()["pid"] == p.pid
            check(c, root, ext)
        finally:
            if p.poll() is None:
                p.terminate()
            p.wait(timeout=10)


if __name__ == "__main__":
    main(sys.argv[1], Path(sys.argv[2]))
