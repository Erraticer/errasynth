"""Round-trip test for the Serum .fxp save path.

    python scripts/_fxp_save_test.py

1. launch the standalone with a fresh state
2. set a spread of distinctive values across every section the exporter covers
   (oscillators, sub, envelopes, filter, LFO rate, macros, FX wet) and wire one
   modulation
3. save the live state as .fxp through the ControlServer's new save command
4. check the container bytes (CcnK/FPCh/XfsX + zlib 0x78 header)
5. scramble the values, import the saved .fxp back, compare every param

Lossy legs are expected (Serum stores display-space values, LFO rates quantise
to the rate table), so each param carries its own tolerance and the report
prints the delta rather than just pass/fail.

Self-locating (multi-workspace rework, 2026-09-29)
--------------------------------------------------
REPO is derived from this file's own location, so the script always talks to the
worktree it lives in: tools/ comes from that worktree, never from a hard-coded
master checkout.  Environment overrides:
    ERRA_TOOLS   directory holding errasynth_client.py   (default <repo>/tools)
    ERRA_EXE     binary under test                       (default installed build)

Clean-up before launch is scoped by PATH (tools/erra_procs.py), not by image
name: `ErraSynth.exe` is also the name of the copy installed under D:/errasynth,
and `taskkill /IM ErraSynth.exe` would take that instance down with the test.
"""
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))          # <repo>/scripts
REPO = os.path.dirname(HERE)                               # the worktree itself
TOOLS = os.environ.get("ERRA_TOOLS") or os.path.join(REPO, "tools")
sys.path.insert(0, HERE)
sys.path.insert(0, TOOLS)

import errasynth_client as osx                                   # noqa: E402
from erra_procs import kill_instances_of                          # noqa: E402

# 装机位置已收敛到 D:/errasynth，旧的 D:/Plugins/Erraticer/ErraSynth 被删了 ——
# 默认值留在旧路径上的后果与 _acceptance.py 那处一模一样（无端报「起不来」）。
# （同一份解析在 _acceptance.py 里有一份，改这里记得同步那个。）
def _pick_exe():
    for path in (r"D:/errasynth/ErraSynth.exe",                                       # 装机点
                 r"C:/osb/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe"):     # 主构建树
        if os.path.exists(path):
            return path
    return r"D:/errasynth/ErraSynth.exe"

EXE = os.environ.get("ERRA_EXE") or _pick_exe()
FXP = os.path.join(HERE, "_rt_save.fxp")

# name -> (value to set, tolerance for the round trip)
CHECKS = {
    "osc_1_level":            (0.73,  0.02),
    "osc_2_level":            (0.40,  0.02),
    "osc_1_pan":              (0.30,  0.02),   # vital -1..1, set raw engine value
    "osc_1_transpose":        (7.0,   0.02),   # 7 semitones -> oct 0 semi 7
    "osc_1_tune":             (0.35,  0.05),
    "osc_1_unison_voices":    (5.0,   0.6),    # 16-step quantised on the way back
    "osc_1_wave_frame":       (0.55,  0.02),
    "osc_3_on":               (1.0,   0.02),
    "osc_3_level":            (0.5,   0.03),   # sub, sqrt leg
    "filter_1_on":            (1.0,   0.02),
    "env_1_attack":           (0.35,  0.05),
    "env_1_decay":            (0.45,  0.05),
    "env_1_sustain":          (0.6,   0.02),
    "env_1_release":          (0.5,   0.06),
    "filter_1_cutoff":        (60.0,  0.3),    # semitones domain
    "filter_1_resonance":     (0.35,  0.02),
    "filter_1_mix":           (0.8,   0.02),
    "reverb_on":              (1.0,   0.02),
    "reverb_dry_wet":         (0.4,   0.03),
    "reverb_size":            (0.6,   0.03),
    "macro_control_1":        (0.42,  0.02),
    "lfo_1_tempo":            (8.0,   0.9),    # quantised to the rate table
}


def launch():
    # Path-scoped on purpose, not `taskkill /IM ErraSynth.exe`: the copy
    # installed under D:/errasynth answers to the same image name but is a
    # different binary, and this test only needs the one it is about to start.
    # See tools/erra_procs.py.
    kill_instances_of(EXE)
    time.sleep(1.0)
    return subprocess.Popen([EXE],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def main():
    proc = launch()
    c = None
    for _ in range(60):
        try:
            c = osx.connect(pid=proc.pid)
            break
        except osx.NotFound:
            time.sleep(0.5)
    if c is None:
        print("FAIL: no control server")
        return 1

    print("connected:", c.hello().get("controls"), "controls")

    # ---- 1. plant values -------------------------------------------------
    for name, (value, _) in CHECKS.items():
        got = c.set(name, value)
        if abs(got - value) > 1e-3:
            print(f"  note: {name} clamped {value} -> {got}")
    mod = c.mod_connect("lfo_1", "osc_1_level", amount=0.3)
    print("mod connect slot:", mod)

    # ---- 2. save as .fxp --------------------------------------------------
    if os.path.exists(FXP):
        os.remove(FXP)
    r = c.save_preset(FXP)
    print("save:", r.get("message"))
    if not r.get("saved"):
        print("FAIL: save reported failure")
        return 1
    if not os.path.exists(FXP):
        print("FAIL: no file written")
        return 1

    blob = open(FXP, "rb").read()
    # The VST2 preset container has a *60*-byte header and big-endian sizes:
    #   0x00 'CcnK'  0x04 byteSize(=whole file)  0x08 'FPCh'  0x0C 1
    #   0x10 'XfsX'  0x14 1  0x18 1  0x1C name[28]  0x38 chunkSize  0x3C zlib
    # This check used to look for the zlib stream at 0x40 and never looked at
    # the two length fields, which is why it stayed green while every file we
    # wrote was unopenable in Serum.  3552 of Serum's own .fxp agree with the
    # layout above, so that is what we assert now.
    import struct
    header_ok = blob[:4] == b"CcnK" and blob[8:12] == b"FPCh" and blob[16:20] == b"XfsX"
    size_ok = len(blob) >= 60 and struct.unpack(">I", blob[4:8])[0] == len(blob)
    chunk_ok = len(blob) >= 60 and struct.unpack(">I", blob[56:60])[0] == len(blob) - 60
    zlib_ok = len(blob) > 60 and blob[0x3C] == 0x78

    # Everything after the header is: zlib1 | zlib2 | 4-byte LE len(zlib1).
    # Measured over 3556 presets in the live library:
    #   * zlib2 always exists; with no embedded wavetable it is the fixed
    #     8-byte empty stream 78 01 03 00 00 00 00 01 (all 1422 such presets)
    #   * the trailer is mandatory - the only 3 library files without it are
    #     all INVALID in Serumpresetdb.dat
    # A file missing either one is rejected, which is exactly what happened to
    # every export before 2026-10-27.
    import zlib as _zlib
    z1_len = None
    tail_ok = two_ok = False
    if zlib_ok:
        d = _zlib.decompressobj()
        d.decompress(blob[0x3C:])
        z1_len = len(blob[0x3C:]) - len(d.unused_data)
        rest = blob[0x3C + z1_len:]
        body, trailer = rest[:-4], rest[-4:]
        tail_ok = len(rest) >= 8 and struct.unpack("<i", trailer)[0] == z1_len
        two_ok = body == bytes.fromhex("7801030000000001") or body[:1] == b"\x78"

    print(f"container: header={'OK' if header_ok else 'BAD'} "
          f"byteSize={'OK' if size_ok else 'BAD'} "
          f"chunkSize={'OK' if chunk_ok else 'BAD'} "
          f"zlib={'OK' if zlib_ok else 'BAD'} "
          f"stream2={'OK' if two_ok else 'BAD'} "
          f"trailer={'OK' if tail_ok else 'BAD'} size={len(blob)}")
    if not (header_ok and size_ok and chunk_ok and zlib_ok and two_ok and tail_ok):
        print("FAIL: container bytes")
        return 1

    # ---- 3. scramble, then read the saved file back -----------------------
    scramble = {name: 0.5 for name in CHECKS}
    c.set_many(scramble)
    c.mod_disconnect("lfo_1", "osc_1_level")

    imp = c.import_preset(FXP)
    print("import:", imp.get("message"))
    if not imp.get("imported"):
        print("FAIL: import of our own fxp failed")
        return 1

    # ---- 4. compare --------------------------------------------------------
    values = c.get_many(list(CHECKS.keys()))
    bad = 0
    for name, (want, tol) in CHECKS.items():
        got = values[name]
        delta = abs(got - want)
        verdict = "ok" if delta <= tol else "DIFF"
        if verdict == "DIFF":
            bad += 1
        print(f"  {name:24s} want {want:8.3f}  got {got:8.3f}  d={delta:.3f}  {verdict}")

    mods = c.mod_list()
    back = [m for m in mods if m.get("source") == "lfo_1"
            and m.get("destination") == "osc_1_level"]
    if back:
        amt = back[0].get("amount", 0.0)
        print(f"  modulation lfo_1->osc_1_level restored, amount={amt:.3f}")
    else:
        print("  FAIL: modulation lfo_1->osc_1_level missing after round trip")
        bad += 1

    print("RESULT:", "PASS" if bad == 0 else f"{bad} DIFF")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
