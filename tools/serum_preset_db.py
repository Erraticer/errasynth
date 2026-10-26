"""Read Serum's own preset index and tell whether it accepted a .fxp.

Serum stores the verdict in %APPDATA%\\Xfer\\Serumpresetdb.dat (SQLite):

    DateCreated = 'INVALID'   -> the file was refused and never loaded
    ChunkVersion = 0.0        -> the chunk's float at 0x5548 read as zero, which
                                 is exactly what makes it INVALID

This is the only machine-checkable signal we have: Serum exposes no command line
for presets and its VST3 state is a private container, so "did it load" used to
need a human looking at the OSC panel. It does not any more.

Usage:
    python tools/serum_preset_db.py            # every preset under the folder we test in
    python tools/serum_preset_db.py --all-bad  # every row Serum refuses, whole library
"""
import argparse
import os
import shutil
import sqlite3
import tempfile

DB = os.path.join(os.environ.get("APPDATA", ""), "Xfer", "Serumpresetdb.dat")
TEST_DIR = "ErraSynth Test"


def load_rows():
    if not os.path.exists(DB):
        raise SystemExit("no Serum index at " + DB)
    tmp = os.path.join(tempfile.gettempdir(), "serumpresetdb_copy.dat")
    shutil.copyfile(DB, tmp)          # Serum keeps it open while running
    con = sqlite3.connect(tmp)
    cur = con.cursor()
    sql = ("select PresetDisplayName, PresetRelativePath, DateCreated, ChunkVersion,"
           " Category, Author from SerumPresetTable")
    rows = list(cur.execute(sql))
    con.close()
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--all-bad", action="store_true",
                    help="list every row the whole library refuses, not just ours")
    ap.add_argument("--dir", default=TEST_DIR, help="relative path to filter on")
    args = ap.parse_args()

    rows = load_rows()
    if args.all_bad:
        picked = [r for r in rows if r[2] == "INVALID"]
    else:
        picked = [r for r in rows if args.dir in (r[1] or "")]

    ok = bad = 0
    print("%-34s %-10s %-6s %s" % ("preset", "status", "ver", "folder"))
    for name, rel, created, ver, cat, author in sorted(picked, key=lambda r: r[0] or ""):
        invalid = created == "INVALID"
        ok += not invalid
        bad += invalid
        print("%-34s %-10s %-6s %s" % (
            (name or "")[:34], "INVALID" if invalid else "ok",
            "%.3f" % (ver or 0), rel))
    print()
    print("loaded %d / refused %d" % (ok, bad))
    print("index: %s" % DB)
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
