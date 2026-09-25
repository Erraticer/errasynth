"""List every wavetable / noise sample a preset library references but cannot find.

Serum stores a reference, never the audio, so a preset only sounds right if the
.wav it names is reachable.  This walks a preset library, resolves each reference
through exactly the same fallback ladder the importer uses (RefResolver in
Source/FxpVitalConverter.h), and reports what falls off the end - aggregated by
file name, so you can see which few files would fix the most presets, and also
per preset, so you can see which sounds are affected.

The ladder, per slot (rung 1..3 plus the cross-folder last resort):

    1. <root>/<normalised ref>            exact, then case-insensitive
    2. <root>/<prefix><normalised ref>    e.g. the "S2 Tables/" prefix
    3. <root>/<last two segments>          category/name.wav
    4. <root>/**/<basename>                anywhere below the root
    5. same basename in the *other* root   a table found under Noises, or back

Usage:
    python tools/missing_wavetables.py
    python tools/missing_wavetables.py --serum1 D:/lib1 --serum2 D:/lib2 --out reports
"""

from __future__ import annotations

import argparse
import collections
import csv
import os
import re
import struct
import sys
import zlib

# ---------------------------------------------------------------- refs in files

# Serum stores references to .wav, .flac and .aif alike; Serum 2's own sample pack is
# mostly flac, so anything less than this set silently hides most of its samples.
AUDIO_EXTS = (".wav", ".flac", ".aif", ".aiff", ".ogg")


def is_audio(name):
    return name.lower().endswith(AUDIO_EXTS)


# Serum 1 .fxp: three fixed cstring slots inside the zlib blob
S1_SLOTS = (("oscA", 0x3C08, "tables"), ("oscB", 0x3E08, "tables"),
            ("noise", 0x4008, "noises"))
# Serum 2 .SerumPreset: CBOR, keyed paths
S2_WT = re.compile(r"^/?Oscillator(\d)/WTOsc\d/relativePathToWT$")
S2_NOISE = re.compile(r"^/?Oscillator(\d)/NoiseOsc\d/relativePathToNoiseSample$")


def inflate(path):
    raw = open(path, "rb").read()
    for i in range(len(raw) - 2):
        if raw[i] != 0x78:
            continue
        try:
            out = zlib.decompressobj().decompress(raw[i:])
        except zlib.error:
            continue
        if len(out) > 0x2000:
            return out
    return None


def cstr(blob, off, span=512):
    if off + 8 > len(blob):
        return None
    end = blob.find(b"\0", off, min(off + span, len(blob)))
    if end < 0:
        end = min(off + span, len(blob))
    raw = bytes(blob[off:end])
    if not raw:
        return ""
    if any(c < 0x20 or c > 0x7E for c in raw):
        return None
    return raw.decode("ascii")


def s1_refs(path):
    """[(slot, ref)] for a Serum 1 preset."""
    blob = inflate(path)
    if blob is None:
        return None
    out = []
    for name, off, folder in S1_SLOTS:
        ref = cstr(blob, off)
        if ref and is_audio(ref):
            out.append((name, ref, folder))
    return out


def s2_refs(path):
    """[(slot, ref)] for a Serum 2 preset."""
    import cbor2
    import zstandard

    raw = open(path, "rb").read()
    off = 9
    (jlen,) = struct.unpack_from("<Q", raw, off)
    off += 8 + jlen
    off += 4 + 4
    patch = cbor2.loads(zstandard.ZstdDecompressor().decompress(raw[off:]))
    if not isinstance(patch, dict):
        return None

    out = []

    def walk(node, path):
        if isinstance(node, dict):
            for k, v in node.items():
                walk(v, path + "/" + str(k))
        elif isinstance(node, list):
            for i, v in enumerate(node):
                walk(v, "%s[%d]" % (path, i))
        elif isinstance(node, str) and is_audio(node):
            m = S2_WT.match(path)
            if m:
                out.append(("osc%d" % (int(m.group(1)) + 1), node, "tables"))
                return
            m = S2_NOISE.match(path)
            if m:
                out.append(("noise%d" % (int(m.group(1)) + 1), node, "noises"))

    walk(patch, "")
    return out


# ---------------------------------------------------------------- the ladder

def normalise(ref):
    """Backslashes to slashes, drop the drive letter, drop . and .. segments."""
    r = ref.replace("\\", "/").strip()
    if len(r) > 1 and r[1] == ":":
        r = r[2:]
    parts = [p for p in r.lstrip("/ ").split("/") if p not in ("", ".", "..")]
    return "/".join(parts)


class Lib:
    """One wav root, indexed the way RefResolver indexes it."""

    def __init__(self, root, prefixes=()):
        self.root = root
        self.prefixes = list(prefixes)
        self.by_rel = {}
        self.by_name = {}
        self.count = 0
        if root and os.path.isdir(root):
            for dp, _, files in os.walk(root):
                for f in files:
                    if not is_audio(f):
                        continue
                    full = os.path.join(dp, f)
                    rel = os.path.relpath(full, root).replace(os.sep, "/")
                    self.by_rel[rel] = full
                    self.by_rel.setdefault(rel.lower(), full)
                    self.by_name.setdefault(f.lower(), full)
                    self.count += 1

    @property
    def usable(self):
        return bool(self.root and os.path.isdir(self.root))

    def probe(self, ref):
        """(rung, path) with rung 1..5, or (None, None)."""
        if not self.usable:
            return None, None
        rel = normalise(ref)
        if not rel:
            return None, None

        def hit(cand):
            return self.by_rel.get(cand) or self.by_rel.get(cand.lower())

        f = hit(rel)
        if f:
            return 1, f

        for pfx in self.prefixes:
            f = hit(pfx + rel)
            if f:
                return 2, f

        parts = rel.split("/")
        if len(parts) >= 2:
            f = hit("/".join(parts[-2:]))
            if f:
                return 3, f
        return None, None

    def by_basename(self, ref):
        return self.by_name.get(normalise(ref).split("/")[-1].lower())


def resolve(ref, folder, libs, fallback):
    """Full ladder including the cross-folder last resort.

    `libs` is the root this format actually resolves against; `fallback` holds the
    libs from the other library, tried by basename last (rung 5).
    """
    rung, path = libs[folder].probe(ref)
    if path:
        return rung, path, folder
    p = libs[folder].by_basename(ref)
    if p:
        return 4, p, folder
    for name, lib in fallback.items():
        p = lib.by_basename(ref)
        if p:
            return 5, p, name
    return None, None, None


def scan(label, root, refs_of, libs, fallback, exts):
    """Walk one preset library and resolve every reference it makes."""
    files = []
    for dp, _, fs in os.walk(root):
        for f in fs:
            if os.path.splitext(f)[1].lower() in exts:
                files.append(os.path.join(dp, f))
    files.sort()

    rung = collections.Counter()
    total = collections.Counter()
    unparsed = 0
    missing = collections.defaultdict(lambda: {"presets": [], "refs": set(), "slots": set()})
    rows = []
    slot_miss = collections.Counter()

    for path in files:
        try:
            refs = refs_of(path)
        except Exception:
            refs = None
        if refs is None:
            unparsed += 1
            continue
        rel_preset = os.path.relpath(path, root).replace(os.sep, "/")
        for slot, ref, folder in refs:
            total[folder] += 1
            r, found, where = resolve(ref, folder, libs, fallback)
            if found:
                rung["%s_r%d" % (folder, r)] += 1
            else:
                rung["%s_miss" % folder] += 1
                slot_miss[slot] += 1
                key = normalise(ref).split("/")[-1]
                entry = missing[key]
                if rel_preset not in entry["presets"]:
                    entry["presets"].append(rel_preset)
                entry["refs"].add(ref)
                entry["slots"].add(slot)
                rows.append({"library": label, "preset": rel_preset, "slot": slot,
                             "reference": ref, "missing_file": key})

    return {"label": label, "root": root, "files": len(files), "unparsed": unparsed,
            "total": total, "rung": rung, "missing": missing, "rows": rows,
            "slot_miss": slot_miss}


def report(results, out_dir):
    lines = []
    add = lines.append

    add("# Missing wavetables and noise samples\n")
    add("Generated by `tools/missing_wavetables.py`.  References are resolved with the")
    add("same fallback ladder the importer uses, so anything listed here is what the")
    add("plugin itself cannot find.\n")

    for res in results:
        add("\n## %s\n" % res["label"])
        add("Root: `%s`  \nPresets scanned: %d%s\n"
            % (res["root"], res["files"],
               "  (%d unreadable)" % res["unparsed"] if res["unparsed"] else ""))
        if not res["total"]:
            add("No external references at all - every preset builds its own tables.\n")
            continue

        add("| kind | refs | resolved | missing | r1 exact | r2 prefix | r3 tail | r4 basename | r5 other lib |")
        add("|---|---|---|---|---|---|---|---|---|")
        for folder in sorted(res["total"]):
            tot = res["total"][folder]
            miss = res["rung"]["%s_miss" % folder]
            ok = tot - miss
            add("| %s | %d | %d (%.1f%%) | %d | %d | %d | %d | %d | %d |"
                % (folder, tot, ok, 100.0 * ok / tot, miss,
                   res["rung"]["%s_r1" % folder], res["rung"]["%s_r2" % folder],
                   res["rung"]["%s_r3" % folder], res["rung"]["%s_r4" % folder],
                   res["rung"]["%s_r5" % folder]))

        if not res["missing"]:
            add("\nEverything resolves.\n")
            continue

        entries = sorted(res["missing"].items(), key=lambda kv: -len(kv[1]["presets"]))
        add("\n### Files to source (%d distinct)\n" % len(entries))
        add("Sorted by how many presets each one would fix.\n")
        add("| file | presets | slots | example reference |")
        add("|---|---|---|---|")
        for name, e in entries[:60]:
            add("| `%s` | %d | %s | `%s` |"
                % (name, len(e["presets"]), ",".join(sorted(e["slots"])),
                   sorted(e["refs"])[0]))
        if len(entries) > 60:
            add("\n... and %d more, see the CSV.\n" % (len(entries) - 60))

        add("\n### Worst affected presets\n")
        per_preset = collections.Counter()
        for row in res["rows"]:
            per_preset[row["preset"]] += 1
        for name, n in per_preset.most_common(15):
            add("* `%s` - %d missing" % (name, n))
        add("")

    text = "\n".join(lines) + "\n"
    md = os.path.join(out_dir, "missing_wavetables.md")
    with open(md, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(text)

    csv_path = os.path.join(out_dir, "missing_wavetables.csv")
    fieldnames = ["library", "preset", "slot", "reference", "missing_file"]
    with open(csv_path, "w", encoding="utf-8", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=fieldnames)
        w.writeheader()
        for res in results:
            w.writerows(res["rows"])
    return md, csv_path


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    docs = os.path.join(os.path.expanduser("~"), "Documents", "Xfer")
    ap.add_argument("--serum1", default=os.environ.get("OPEN_SYNTH_SERUM_DIR")
                    or os.path.join(docs, "Serum Presets"))
    ap.add_argument("--serum2", default=os.environ.get("OPEN_SYNTH_SERUM2_DIR")
                    or os.path.join(docs, "Serum 2 Presets"))
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "reports"))
    args = ap.parse_args(argv)

    s1 = os.path.join(args.serum1, "Presets")
    s2 = os.path.join(args.serum2, "Presets")
    out_dir = os.path.abspath(args.out)
    os.makedirs(out_dir, exist_ok=True)
    if not any(os.path.isdir(p) for p in (s1, s2)):
        print("no preset library found; pass --serum1 / --serum2", file=sys.stderr)
        return 2

    print("indexing wav roots ...")
    s1_tables = Lib(os.path.join(args.serum1, "Tables"))
    s1_noises = Lib(os.path.join(args.serum1, "Noises"))
    s2_tables = Lib(os.path.join(args.serum2, "Tables"), prefixes=("S2 Tables/",))
    # Serum 2's noise samples are not under a "Noises" folder - they live in
    # Samples/, mostly as .flac.  Pointing the index at Noises made every one of
    # them look missing even when the pack shipped it.
    s2_noises = Lib(os.path.join(args.serum2, "Samples"))

    roots = {
        "serum1": {"tables": s1_tables, "noises": s1_noises},
        "serum2": {"tables": s2_tables, "noises": s2_noises},
    }
    for key in ("serum1", "serum2"):
        for kind in ("tables", "noises"):
            lib = roots[key][kind]
            print("  %-7s %-7s %5d wav in %s"
                  % (key, kind, lib.count, lib.root if lib.usable else lib.root + "  <missing>"))

    results = []
    if os.path.isdir(s1):
        results.append(scan("Serum 1 library", s1, s1_refs, roots["serum1"],
                            {"tables@serum2": s2_tables, "noises@serum2": s2_noises},
                            {".fxp"}))
    if os.path.isdir(s2):
        results.append(scan("Serum 2 library", s2, s2_refs, roots["serum2"],
                            {"tables@serum1": s1_tables, "noises@serum1": s1_noises},
                            {".serumpreset"}))

    md, csv_path = report(results, out_dir)
    for res in results:
        tot = sum(res["total"].values())
        miss = sum(v for k, v in res["rung"].items() if k.endswith("_miss"))
        print("%-20s %5d files  %6d refs  %6d missing (%.1f%%)"
              % (res["label"], res["files"], tot, miss,
                 100.0 * miss / max(1, tot)))
    print("\nwrote %s" % md)
    print("wrote %s" % csv_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
