"""Rank what the converter has to approximate, by importing a whole library.

`Ctx::note()` has always collected "unsupported: ..." / "approximation: ..."
strings and then thrown them away, so the size of the conversion gap was never
measurable.  They are on the control port now (the `notes`, `dropped` and
`missing` arrays on an import reply), which makes this possible: walk a preset
library, import each preset, and count what came back.

Notes are bucketed by their prefix and then by the first few words, so the
report answers "which gap would fixing one thing close the most presets" instead
of listing four thousand sentences.

Usage:
    python tools/scan_conversion_gaps.py
    python tools/scan_conversion_gaps.py --library serum2
    python tools/scan_conversion_gaps.py --limit 200 --out reports
"""

from __future__ import annotations

import argparse
import collections
import csv
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import errasynth_client as osx                                        # noqa: E402

EXE = r"C:/osb/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe"
DOCS = os.path.join(os.path.expanduser("~"), "Documents", "Xfer")

PREFIXES = ("unsupported", "approximation", "unknown", "conflict", "bypassed")


def bucket(note):
    """('unsupported', 'FX bus') for 'unsupported: FX bus 1 with Delay'."""
    head, _, rest = note.partition(":")
    head = head.strip()
    rest = rest.strip()
    if head not in PREFIXES:
        # free-form note; key it on its own first words
        head, rest = "note", note
    words = rest.split()
    key = " ".join(words[:3]) if words else "(empty)"
    return head, key


def launch():
    if osx.discover(clean_stale=False):
        print("已有实例在跑")
        return None
    p = subprocess.Popen([EXE])
    for _ in range(120):
        time.sleep(0.25)
        if osx.discover(clean_stale=False):
            live = osx.discover(clean_stale=False)
            print("已启动 pid=%s port=%s" % (live[0].pid, live[0].port))
            return p
    raise SystemExit("standalone 没起来")


def collect(root, exts, limit):
    files = []
    for dp, _, fs in os.walk(root):
        for f in fs:
            if os.path.splitext(f)[1].lower() in exts:
                files.append(os.path.join(dp, f))
    files.sort()
    if limit and len(files) > limit:
        step = len(files) / float(limit)
        files = [files[int(i * step)] for i in range(limit)]
    return files


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--serum1", default=os.environ.get("ERRA_SYNTH_SERUM_DIR")
                    or os.path.join(DOCS, "Serum Presets"))
    ap.add_argument("--serum2", default=os.environ.get("ERRA_SYNTH_SERUM2_DIR")
                    or os.path.join(DOCS, "Serum 2 Presets"))
    ap.add_argument("--library", choices=["both", "serum1", "serum2"], default="both")
    ap.add_argument("--limit", type=int, default=0,
                    help="sample at most N presets per library (0 = all)")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                  "..", "reports"))
    args = ap.parse_args(argv)

    jobs = []
    if args.library in ("both", "serum1"):
        r = os.path.join(args.serum1, "Presets")
        if os.path.isdir(r):
            jobs.append(("Serum 1", r, {".fxp"}, args.limit or 800))
    if args.library in ("both", "serum2"):
        r = os.path.join(args.serum2, "Presets")
        if os.path.isdir(r):
            jobs.append(("Serum 2", r, {".serumpreset"}, args.limit))
    if not jobs:
        print("no library found", file=sys.stderr)
        return 2

    out_dir = os.path.abspath(args.out)
    os.makedirs(out_dir, exist_ok=True)

    proc = launch()
    totals = {}
    rows = []
    try:
        with osx.connect() as s:
            for label, root, exts, limit in jobs:
                files = collect(root, exts, limit)
                print("\n%s: %d presets" % (label, len(files)))
                counts = collections.Counter()
                examples = {}
                dropped = collections.Counter()
                missing = collections.Counter()
                failed = []
                for i, path in enumerate(files):
                    rel = os.path.relpath(path, root).replace(os.sep, "/")
                    try:
                        reply = s.import_preset(path)
                    except Exception as e:
                        failed.append((rel, str(e)))
                        continue
                    if not reply.get("imported"):
                        failed.append((rel, reply.get("message", "?")))
                        continue
                    got = set()
                    for note in reply.get("notes") or []:
                        head, key = bucket(note)
                        counts[(head, key)] += 1
                        examples.setdefault((head, key), rel)
                        got.add((head, key))
                    for d in reply.get("dropped") or []:
                        dropped[d] += 1
                    for m in reply.get("missing") or []:
                        missing[os.path.basename(m)] += 1
                    rows.append({"library": label, "preset": rel,
                                 "notes": len(reply.get("notes") or []),
                                 "dropped": len(reply.get("dropped") or []),
                                 "missing": len(reply.get("missing") or []),
                                 "kinds": ";".join("%s: %s" % (h, k) for h, k in sorted(got)),
                                 "detail": " | ".join(reply.get("notes") or [])})
                    if (i + 1) % 200 == 0:
                        print("  %d/%d" % (i + 1, len(files)))
                totals[label] = {"files": files, "counts": counts, "examples": examples,
                                 "dropped": dropped, "missing": missing, "failed": failed}
                print("  imported %d, failed %d"
                      % (len(files) - len(failed), len(failed)))
    finally:
        if proc:
            proc.terminate()

    lines = []
    add = lines.append
    add("# Conversion gaps across the preset libraries\n")
    add("Produced by `tools/scan_conversion_gaps.py`: each preset is imported through")
    add("the running plugin and the converter's own notes are counted.  A *note* is the")
    add("converter saying it substituted or dropped something; `dropped` is a parameter")
    add("name Vital has no home for, which is always a bug worth reading.\n")

    for label, d in totals.items():
        add("\n## %s\n" % label)
        good = len(d["files"]) - len(d["failed"])
        add("%d presets imported, %d failed.\n" % (good, len(d["failed"])))
        if d["counts"]:
            add("| note | kind | presets | example |")
            add("|---|---|---|---|")
            for (head, key), n in d["counts"].most_common(30):
                add("| %s | %s | %d | `%s` |" % (key, head, n, d["examples"][(head, key)]))
        else:
            add("No notes: every preset converted with nothing substituted.\n")
        if d["dropped"]:
            add("\n### Parameters Vital does not know (%d distinct)\n"
                % len(d["dropped"]))
            add("| parameter | presets |")
            add("|---|---|")
            for name, n in d["dropped"].most_common(30):
                add("| `%s` | %d |" % (name, n))
        if d["missing"]:
            add("\n### Referenced .wav files not found (%d distinct)\n" % len(d["missing"]))
            add("| file | presets |")
            add("|---|---|")
            for name, n in d["missing"].most_common(20):
                add("| `%s` | %d |" % (name, n))
        if d["failed"]:
            add("\n### Imports that failed (%d)\n" % len(d["failed"]))
            for rel, why in d["failed"][:20]:
                add("* `%s` - %s" % (rel, why))
        add("")

    md = os.path.join(out_dir, "conversion_gaps.md")
    with open(md, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(lines) + "\n")
    csv_path = os.path.join(out_dir, "conversion_gaps.csv")
    fields = ["library", "preset", "notes", "dropped", "missing", "kinds", "detail"]
    with open(csv_path, "w", encoding="utf-8", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=fields)
        w.writeheader()
        w.writerows(rows)
    print("\nwrote %s" % md)
    print("wrote %s" % csv_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
