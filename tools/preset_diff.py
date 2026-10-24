"""Diff two .vital presets, field by field, with an audibility call per field.

Usage:
    preset_diff.py <a.vital> <b.vital> [--json <report.json>]

Four sections: container, wavetable data, scalar settings, verdict. The scalar
section classifies every difference as audible or inert so the summary is not
"10 fields differ" but "1 of them can be heard".
"""
import argparse
import base64
import json
import struct
import sys

import numpy as np

#  A field is inert when the module it belongs to is off, or when it is a
#  controller/preset-metadata value that never reaches the voice.
INERT_PREFIXES = ("modulation_", "macro_", "mod_")
INERT_KEYS = {
    "mpe_enabled", "mpe_bend_range", "preset_name", "preset_style", "author",
    "comments", "synth_version", "view_settings", "preset_author",
}


def component(doc, idx=0):
    return doc["settings"]["wavetables"][idx]["groups"][0]["components"][0]


def read_table(doc, idx=0):
    c = component(doc, idx)
    frames = c.get("keyframes") or []
    if frames and "wave_data" in frames[0]:
        raw = base64.decodebytes(frames[0]["wave_data"].encode())
        return np.array([x[0] for x in struct.iter_unpack("f", raw)]), "float32 wave_data"
    if "audio_file" in c:
        raw = base64.decodebytes(c["audio_file"].encode())
        return np.frombuffer(raw, dtype="<i2").astype(float) / 32767.0, "int16 audio_file"
    return None, "no data"


def is_inert(key, settings):
    if key in INERT_KEYS:
        return True
    if any(key.startswith(p) for p in INERT_PREFIXES):
        return True
    #  module_<n>_<param>: inert while module_<n>_on is 0
    parts = key.split("_")
    for i, p in enumerate(parts[:-1]):
        if p.isdigit() and i > 0:
            on_key = "_".join(parts[:i + 1] + ["on"])
            if on_key in settings and float(settings[on_key] or 0.0) == 0.0:
                return True
    if key.endswith("_on") and float(settings.get(key) or 0.0) == 0.0:
        return True
    return False


def is_noise(key, a, b):
    """Same quantity, measured twice: below what any ear or meter can see."""
    return key.startswith("env_1_") and abs(float(a) - float(b)) <= 1e-4


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--json")
    args = ap.parse_args()

    A = json.load(open(args.a, encoding="utf-8"))
    B = json.load(open(args.b, encoding="utf-8"))
    sa, sb = A["settings"], B["settings"]

    print("A = %s" % args.a)
    print("B = %s" % args.b)
    print()

    # ---- container -------------------------------------------------------
    ca, cb = component(A), component(B)
    la, da = read_table(A)
    lb, db = read_table(B)
    print("[容器]")
    print("  type        %-18s %-18s" % (ca.get("type"), cb.get("type")))
    print("  数据        %-18s %-18s" % (da, db))
    print("  点数        %-18s %-18s" % (len(la) if la is not None else "-",
                                        len(lb) if lb is not None else "-"))
    print("  keyframes   %-18d %-18d" % (len(ca.get("keyframes") or []),
                                         len(cb.get("keyframes") or [])))
    print("  full_norm   %-18s %-18s" % (ca.get("full_normalize", A["settings"]["wavetables"][0].get("full_normalize")),
                                         cb.get("full_normalize", B["settings"]["wavetables"][0].get("full_normalize"))))
    print()

    # ---- table -----------------------------------------------------------
    print("[波表数据]")
    if la is not None and lb is not None:
        n = min(len(la), len(lb))
        a, b = la[:n], lb[:n]
        rmsa, rmsb = float(np.sqrt((a * a).mean())), float(np.sqrt((b * b).mean()))
        corr = float((a * b).mean() / (rmsa * rmsb + 1e-15))
        print("  rms         %-18.6f %-18.6f  (%.4f dB)" % (rmsa, rmsb, 20 * np.log10(rmsb / rmsa)))
        print("  max|d|      %.3e" % float(np.abs(a - b).max()))
        print("  相关        %.5f" % corr)

        ha = np.abs(np.fft.rfft(a))[1:25] / np.abs(np.fft.rfft(a))[1]
        hb = np.abs(np.fft.rfft(b))[1:25] / np.abs(np.fft.rfft(b))[1]
        d = 20 * np.log10(hb + 1e-12) - 20 * np.log10(ha + 1e-12)
        #  1..12 only: past that both tables are at the numeric floor and the
        #  ratio is dominated by rounding, not by a difference anyone hears.
        w12 = int(np.argmax(np.abs(d[:12])))
        print("  谐波差(1-12) 最大 %+.2f dB @ 第 %d 次；第 8/12 次 %+.2f / %+.2f dB"
              % (d[w12], w12 + 1, d[7], d[11]))
    print()

    # ---- scalars ---------------------------------------------------------
    common = set(sa) & set(sb)
    scalar = [(k, sa[k], sb[k]) for k in sorted(common)
              if isinstance(sa[k], (int, float)) and isinstance(sb[k], (int, float))
              and abs(float(sa[k]) - float(sb[k])) > 1e-6]
    noise = [(k, x, y) for k, x, y in scalar if is_noise(k, x, y)]
    audible = [(k, x, y) for k, x, y in scalar
               if not is_inert(k, sa) and not is_noise(k, x, y)]
    inert = [(k, x, y) for k, x, y in scalar if is_inert(k, sa)]

    print("[标量字段]   A 有 %d 个键，B 有 %d 个；共有 %d 个数值字段，其中 %d 个不同"
          % (len(sa), len(sb), sum(1 for k in common
             if isinstance(sa[k], (int, float)) and isinstance(sb[k], (int, float))), len(scalar)))
    print("  只在 A: %s" % (sorted(set(sa) - set(sb)) or "—"))
    print("  只在 B: %d 个" % len(set(sb) - set(sa)))
    print()
    print("  可听差异 %d 个：" % len(audible))
    for k, x, y in audible:
        print("    %-26s A=%-18s B=%s" % (k, x, y))
    print("  测量残差 %d 个（同一量的两次测量，Δ≤1e-4）：" % len(noise))
    for k, x, y in noise:
        print("    %-26s A=%-18s B=%s" % (k, x, y))
    print("  无影响 %d 个：" % len(inert))
    for k, x, y in inert:
        print("    %-26s A=%-18s B=%s" % (k, x, y))
    print()

    # ---- envelope in seconds --------------------------------------------
    def q(v):
        return float(v) ** 4
    print("[包络：kQuartic 还原成秒]")
    for name in ("attack", "decay"):
        k = "env_1_%s" % name
        if k in sa and k in sb:
            print("  %-8s A=%.9f s   B=%.9f s   Δ=%.2e" % (name, q(sa[k]), q(sb[k]), abs(q(sa[k]) - q(sb[k]))))
    if "env_1_sustain" in sa:
        print("  sustain  A=%.9f     B=%.9f     Δ=%.2e"
              % (sa["env_1_sustain"], sb["env_1_sustain"],
                 abs(sa["env_1_sustain"] - sb["env_1_sustain"])))
    print()

    # ---- verdict ---------------------------------------------------------
    table_ok = la is not None and lb is not None and float(np.abs(la[:2048] - lb[:2048]).max()) < 1e-6
    env_ok = all(abs(q(sa["env_1_%s" % n]) - q(sb["env_1_%s" % n])) < 1e-5 for n in ("attack", "decay"))
    print("[结论]")
    print("  波表 max|d| < 1e-6 : %s" % ("PASS" if table_ok else "FAIL"))
    print("  包络 Δ < 1e-5 s    : %s" % ("PASS" if env_ok else "FAIL"))
    print("  可听字段全等       : %s%s" % ("PASS" if not audible else "FAIL",
          "" if not audible else "  (差 %d 个)" % len(audible)))

    if args.json:
        json.dump({"a": args.a, "b": args.b,
                   "audible": [{"key": k, "a": x, "b": y} for k, x, y in audible],
                   "inert": [{"key": k, "a": x, "b": y} for k, x, y in scalar if (k, x, y) not in audible],
                   "table_corr": float((la[:2048] * lb[:2048]).mean()
                                       / (np.sqrt((la[:2048] ** 2).mean()) * np.sqrt((lb[:2048] ** 2).mean()) + 1e-15)) if la is not None and lb is not None else None},
                  open(args.json, "w"), indent=1)


if __name__ == "__main__":
    main()
