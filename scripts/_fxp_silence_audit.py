"""Find the parameters that make an exported .fxp silent in Serum.

The exporter builds its chunk from a zero-filled buffer, so every parameter it
never writes stays at 0 - which in Serum's normalised space is the *bottom* of
that knob's range.  For most knobs the bottom is harmless; for the ones that
gate audio (master volume, oscillator level, sustain) the bottom is silence.

So compare two populations slot by slot:

    real Serum presets  -> what the library actually stores
    our export          -> what we write

and report every slot where the library is loud and we are zero.  Names come
straight out of SerumTables.h so the report cannot drift from the code.
"""
import glob
import os
import random
import re
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
LIB = os.environ.get("SERUM_LIB")
if not LIB:
    sys.exit("set SERUM_LIB to a folder of Serum presets to audit")

PARAMS_LOW, NPARAMS_LOW = 0x3460, 228
PARAMS_HIGH = 0x4AE0


def param_names():
    src = open(os.path.join(ROOT, "Source", "SerumTables.h"), encoding="utf-8", errors="replace").read()
    body = re.search(r"kParamNames\[\]\s*=\s*\{(.*?)\n\s*\};", src, re.S).group(1)
    return re.findall(r'"((?:[^"\\]|\\.)*)"', body)


def params_of(path):
    b = open(path, "rb").read()
    c = zlib.decompressobj().decompress(b[0x3C:])
    if len(c) < PARAMS_HIGH + 4 * 71:
        return None
    out = []
    for i in range(299):
        off = PARAMS_LOW + 4 * i if i < NPARAMS_LOW else PARAMS_HIGH + 4 * (i - NPARAMS_LOW)
        out.append(struct.unpack("<f", c[off:off + 4])[0])
    return out


def median(xs):
    s = sorted(xs)
    n = len(s)
    if n == 0:
        return 0.0
    return s[n // 2] if n % 2 else 0.5 * (s[n // 2 - 1] + s[n // 2])


def main():
    ours_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "scripts", "_rt_save.fxp")
    if not os.path.exists(ours_path):
        raise SystemExit("missing our export: %s" % ours_path)

    files = glob.glob(os.path.join(LIB, "**", "*.fxp"), recursive=True)
    random.seed(7)
    random.shuffle(files)
    files = files[:1500]
    print("library sample: %d files" % len(files))

    cols = [[] for _ in range(299)]
    used = 0
    for f in files:
        try:
            p = params_of(f)
        except Exception:
            continue
        if p is None:
            continue
        used += 1
        for i, v in enumerate(p):
            cols[i].append(v)
    print("parsed: %d files\n" % used)

    ours = params_of(ours_path)
    names = param_names()

    print("%-4s %-16s %9s %9s %9s %9s" % ("idx", "name", "lib med", "lib p10", "ours", "flag"))
    print("-" * 70)
    rows = []
    for i in range(299):
        col = cols[i]
        if not col:
            continue
        med = median(col)
        p10 = sorted(col)[max(0, len(col) // 10)]
        v = ours[i]
        # library is clearly on, we are clearly off
        flag = ""
        if med - v > 0.15:
            flag = "ZERO" if abs(v) < 1e-6 else "LOW"
        if flag:
            rows.append((i, names[i] if i < len(names) else "?", med, p10, v, flag))

    for r in rows:
        print("%-4d %-16s %9.3f %9.3f %9.3f %9s" % r)
    print("\n%d slots where the library sits above us by more than 0.15" % len(rows))

    # the ones that gate audio, called out separately
    gate = ["MasterVol", "A Vol", "B Vol", "Sub Osc Level", "Noise Level",
            "Env1 Sus", "Env1 Dec", "Fil Cutoff", "Fil Mix", "Osc A On", "Osc B On",
            "Filter On", "A Unison", "A UniBlend"]
    print("\naudio gates:")
    for g in gate:
        if g not in names:
            continue
        i = names.index(g)
        print("  %-16s idx=%-3d lib-med=%.3f ours=%.3f" % (g, i, median(cols[i]) if cols[i] else -1, ours[i]))


if __name__ == "__main__":
    main()
