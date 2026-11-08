#!/usr/bin/env python3
"""Turn a sound designer's drop into pack-ready presets, and say what is wrong.

    python tools/preset_submit.py dropbox/ --author "某某" --dry-run
    python tools/preset_submit.py dropbox/ --author "某某"

Why this exists: a designer works inside the plugin, and the plugin can only
reach two of the four fields a preset needs to be findable. The notes overlay
writes `comments` (good - that is the half only a designer can write). But
`author` and `preset_style` have no editor anywhere in the UI, and `preset_name`
comes from whatever the file happens to be called when it was saved. So every
file that arrives is, by construction, unfindable: `preset_list style:"Pad"`
cannot return it, and the pack cannot say who made it.

Rather than ask a designer to hand-edit JSON, this reads the one thing they
already got right - the file name, `Role - Name.errasynth` - and fills the rest.
Then it runs the same checks the build runs, so a file that comes back clean is
already pack-ready, and a file that does not is reported while the designer still
remembers what they meant.

The original files are never touched. Output goes to --out (default: `pack/`
next to the drop), together with any `<name>_samples/` sidecar, because a preset
that gained sample zones is not one file.
"""

import argparse
import io
import json
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import preset_pack_check as pack          # noqa: E402  - one list of the nine roles

MAX_NOTE = pack.MAX_NOTE_CHARS
MAX_FIRST = pack.MAX_FIRST_LINE_CHARS
PRESSABLE = (".errasynth", ".vital")


class Report:
    def __init__(self):
        self.rows = []

    def add(self, level, name, message):
        self.rows.append((level, name, message))

    def fatal(self, name, message):
        self.add("FATAL", name, message)

    def warn(self, name, message):
        self.add("WARN", name, message)

    def info(self, name, message):
        self.add("INFO", name, message)

    def count(self, level):
        return sum(1 for r in self.rows if r[0] == level)

    def print(self):
        for level, name, message in self.rows:
            print("%-5s %-34s %s" % (level, name, message))


def role_of(stem, roles):
    """`Pad - Slow Bloom` -> `Pad`. The prefix before the first " - "."""
    if " - " not in stem:
        return None
    head = stem.split(" - ", 1)[0].strip()
    for role in roles:
        if role.lower() == head.lower():
            return role
    return None


def preset_paths(target):
    if os.path.isfile(target):
        return [target]
    found = []
    for root, dirs, files in os.walk(target):
        dirs[:] = [d for d in sorted(dirs) if not d.endswith(pack_sidecar_suffix())]
        for name in sorted(files):
            if os.path.splitext(name)[1].lower() in PRESSABLE:
                found.append(os.path.join(root, name))
    return found


def pack_sidecar_suffix():
    return "_samples"


def check_note(note, names, report, where):
    if not note:
        report.fatal(where, "no notes - the NOTES overlay is the only place to write them")
        return
    if len(note) > MAX_NOTE:
        report.fatal(where, "notes are %d characters, over the %d the reply budget allows"
                     % (len(note), MAX_NOTE))
    first = note.split("\n", 1)[0].strip()
    if len(first) > MAX_FIRST:
        report.warn(where, "first line is %d characters; preset_list shows at most %d"
                    % (len(first), MAX_FIRST))
    if names:
        for token in sorted(set(pack.BACKTICK_TOKEN.findall(note))):
            if "_" in token and token not in names:
                report.warn(where, "notes name `%s`, which is not a parameter" % token)


def process(path, roles, author, out_dir, names, report, dry_run):
    stem = os.path.splitext(os.path.basename(path))[0]
    where = os.path.basename(path)

    role = role_of(stem, roles)
    if role is None:
        report.fatal(where, "file name must be `Role - Name` with Role one of: %s"
                     % ", ".join(roles))
        return False

    try:
        doc = json.load(io.open(path, encoding="utf-8"))
    except Exception as exc:                                   # noqa: BLE001
        report.fatal(where, "not readable as JSON: %s" % exc)
        return False

    if not isinstance(doc, dict) or not isinstance(doc.get("settings"), dict):
        report.fatal(where, "no `settings` object - this is not an ErraSynth document")
        return False

    #  preset_name is what the browser shows and what the recipe pairs against.
    #  Derived from the file name rather than trusted: a file saved as "untitled"
    #  and renamed on disk is the normal case, not the exception.
    if str(doc.get("preset_name", "")).strip() != stem:
        if doc.get("preset_name"):
            report.info(where, "preset_name %r -> %r (from the file name)"
                        % (doc.get("preset_name"), stem))
        doc["preset_name"] = stem

    stated = str(doc.get("preset_style", "")).strip()
    if stated and stated.lower() != role.lower():
        #  Two different answers. Refusing rather than picking one: a file called
        #  "Pad - ..." that says preset_style Bass was saved over something, and
        #  guessing which half the designer meant is how the library gets a pad
        #  filed under bass forever.
        report.fatal(where, "preset_style says %r but the file name says %r"
                     % (stated, role))
        return False
    doc["preset_style"] = role

    if str(doc.get("author", "")).strip() != author:
        doc["author"] = author

    check_note(str(doc.get("comments", "")).strip(), names, report, where)

    target = os.path.join(out_dir, os.path.basename(path))
    sidecar = os.path.join(os.path.dirname(path), stem + pack_sidecar_suffix())
    if os.path.isdir(sidecar):
        report.info(where, "carries a %s/ sidecar, copied with it" % pack_sidecar_suffix())

    if not dry_run:
        os.makedirs(out_dir, exist_ok=True)
        #  Compact, the same shape the plugin itself writes (`json.dump()`); an
        #  indented rewrite would make every future diff of this file huge.
        with io.open(target, "w", encoding="utf-8", newline="\n") as f:
            json.dump(doc, f, ensure_ascii=False, separators=(",", ":"))
        if os.path.isdir(sidecar):
            shutil.rmtree(os.path.join(out_dir, stem + pack_sidecar_suffix()),
                          ignore_errors=True)
            shutil.copytree(sidecar, os.path.join(out_dir, stem + pack_sidecar_suffix()))

    report.info(where, "role=%s  notes=%d chars  %s"
                % (role, len(str(doc.get("comments", "")).strip()),
                   "would write " + target if dry_run else "wrote " + target))
    return True


# --------------------------------------------------------------------------
# self test
# --------------------------------------------------------------------------
#
# The rule the rest of this project applies to every checker: one that has never
# been shown a broken input is not a checker. Each case writes a minimal drop to
# a temp directory and runs this script as a subprocess, so what is asserted is
# the same exit code a designer would see.

GOOD_NOTE = """慢起的弦乐感铺底，副歌下面垫着不抢人声。听起来是"进来"而不是"响起"。
和弦铺底、需要留白时选它；要一个立刻出现的音头就不是它，去 Lead 或 Pluck。
决定 1: `env_1_attack` 放到接近一秒 —— 起音只交给它，滤波器不参与起音
变体: 要更暗就降 `filter_1_cutoff`
试听: 按住 C3 两秒松开，应该听到慢起、不刺
配方: recipe/slow_bloom（数值在那里，这里不重复）"""


def _minimal_doc(**extra):
    doc = {"synth_version": "0.0.0", "preset_name": "", "preset_style": "",
           "author": "", "comments": GOOD_NOTE, "settings": {}}
    doc.update(extra)
    return doc


def _run(drop, *extra):
    import subprocess
    cmd = [sys.executable, os.path.abspath(__file__), drop, "--author", "测试"] + list(extra)
    p = subprocess.run(cmd, capture_output=True)
    return p.returncode, (p.stdout + p.stderr).decode("utf-8", "replace")


def self_test():
    import tempfile

    cases = [
        # label, file name, doc overrides, expect exit 0, expect substring
        ("a clean drop passes", "Pad - Slow Bloom.errasynth", {}, True, "RESULT: PASS"),
        ("no role in the file name", "Slow Bloom.errasynth", {}, False, "Role - Name"),
        ("role spelled wrong", "Pads - Slow Bloom.errasynth", {}, False, "Role - Name"),
        ("style and file name disagree", "Pad - Slow Bloom.errasynth",
         {"preset_style": "Bass"}, False, "says 'Bass'"),
        ("notes over the budget", "Pad - Slow Bloom.errasynth",
         {"comments": GOOD_NOTE + "\n" + "长" * 800}, False, "over the 700"),
        ("no notes at all", "Pad - Slow Bloom.errasynth",
         {"comments": ""}, False, "no notes"),
        ("first line over the column", "Pad - Slow Bloom.errasynth",
         {"comments": "慢" * 80 + "\n" + GOOD_NOTE}, True, "at most 60"),
        ("not JSON", "Pad - Broken.errasynth", None, False, "not readable"),
    ]

    failed = 0
    for label, name, patch, expect_ok, needle in cases:
        tmp = tempfile.mkdtemp(prefix="sub-")
        try:
            drop = os.path.join(tmp, "drop")
            os.makedirs(drop)
            path = os.path.join(drop, name)
            with io.open(path, "w", encoding="utf-8") as f:
                if patch is None:
                    f.write("{not json")
                else:
                    json.dump(_minimal_doc(**patch), f, ensure_ascii=False)

            code, out = _run(drop, "--dry-run", "--params", "--out",
                             os.path.join(tmp, "out"))
            problems = []
            if (code == 0) != expect_ok:
                problems.append("exit=%d, expected %s"
                                % (code, "0" if expect_ok else "non-zero"))
            if needle not in out:
                problems.append("output does not mention %r" % needle)

            print("%-5s %-36s %s" % ("ok" if not problems else "FAIL", label,
                                     "; ".join(problems)))
            failed += bool(problems)
        finally:
            import shutil
            shutil.rmtree(tmp, ignore_errors=True)

    #  The write path, not just the report: the three fields the UI cannot edit
    #  are the whole reason this script exists, so check they land.
    tmp = tempfile.mkdtemp(prefix="sub-")
    try:
        drop = os.path.join(tmp, "drop")
        out_dir = os.path.join(tmp, "out")
        os.makedirs(drop)
        json.dump(_minimal_doc(), io.open(os.path.join(drop, "Pad - Slow Bloom.errasynth"),
                                          "w", encoding="utf-8"), ensure_ascii=False)
        code, out = _run(drop, "--out", out_dir)
        written = json.load(io.open(os.path.join(out_dir, "Pad - Slow Bloom.errasynth"),
                                    encoding="utf-8"))
        problems = []
        if written.get("preset_style") != "Pad":
            problems.append("preset_style=%r" % written.get("preset_style"))
        if written.get("author") != "测试":
            problems.append("author=%r" % written.get("author"))
        if written.get("preset_name") != "Pad - Slow Bloom":
            problems.append("preset_name=%r" % written.get("preset_name"))
        if code != 0:
            problems.append("exit=%d" % code)
        print("%-5s %-36s %s" % ("ok" if not problems else "FAIL",
                                 "the fields the UI cannot edit are written",
                                 "; ".join(problems)))
        failed += bool(problems)
    finally:
        import shutil
        shutil.rmtree(tmp, ignore_errors=True)

    print()
    print("cases=%d fail=%d" % (len(cases) + 1, failed))
    print("RESULT: %s" % ("FAIL" if failed else "PASS"))
    return 1 if failed else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("drop", nargs="?",
                        help="a directory of dropped presets, or one file")
    parser.add_argument("--author",
                        help="the designer's credit, written into every file "
                             "(the name they want to be known by)")
    parser.add_argument("--out", help="where the fixed files go; default `pack/` "
                                      "next to the drop")
    parser.add_argument("--dry-run", action="store_true",
                        help="report only, write nothing")
    parser.add_argument("--params", action="store_true",
                        help="check the backticked names in each note against the "
                             "engine's parameter table")
    parser.add_argument("--self-test", action="store_true",
                        help="run this script against a set of deliberately "
                             "broken drops and exit")
    args = parser.parse_args()

    if args.self_test:
        return self_test()

    if not args.drop or not args.author:
        parser.error("drop and --author are both required")

    report = Report()

    try:
        roles = pack.style_rows()
    except Exception as exc:                                   # noqa: BLE001
        report.fatal("PluginProcessor.cpp", "cannot read kStyleRows: %s" % exc)
        report.print()
        return 1

    names = None
    if args.params:
        try:
            import param_coverage
            names = param_coverage.engine_names()
        except Exception as exc:                               # noqa: BLE001
            report.warn("--params", "cannot read the parameter table: %s" % exc)

    out_dir = args.out or os.path.join(
        os.path.dirname(os.path.abspath(args.drop)), "pack")

    paths = preset_paths(args.drop)
    if not paths:
        report.fatal(args.drop, "no .errasynth or .vital files found")
        report.print()
        return 1

    ok = 0
    for path in paths:
        if process(path, roles, args.author.strip(), out_dir, names, report,
                   args.dry_run):
            ok += 1

    report.print()
    print()
    print("files=%d ok=%d fatal=%d warn=%d  author=%r  out=%s%s"
          % (len(paths), ok, report.count("FATAL"), report.count("WARN"),
             args.author, out_dir, "  (dry run)" if args.dry_run else ""))
    print("RESULT: %s" % ("FAIL" if report.count("FATAL") else "PASS"))
    return 1 if report.count("FATAL") else 0


if __name__ == "__main__":
    sys.exit(main())
