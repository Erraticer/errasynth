#!/usr/bin/env python3
"""Check a pack of our own presets against the rules the AI layer depends on.

    python tools/preset_pack_check.py
    python tools/preset_pack_check.py --presets path/to/presets --params

Why this exists: a preset is not a file, it is a promise that something can find
it later. `preset_list style:"Pad"` can only return it if `preset_style` states
one of the nine roles; `preset_read` can only explain it if `comments` says what
it is for; and the recipe that holds its numbers can only be paired with it if
both name each other. Every one of those is invisible in a preset editor - the
sound plays, the file saves, nothing complains - so they are checked here
instead, before the pack is built into the plugin.

Three things are checked, and the reason each one matters:

  * `preset_style` states one of the nine roles. It is the only field the AI can
    filter on. Empty means the preset exists and can never be found by role.
  * `comments` is a real note, under the length the reply budget allows, whose
    first line fits the one column `preset_list meta:true` shows. The rest of the
    note is what `preset_read` hands back as `notes`, and it is the whole reason
    this pack exists at all.
  * the preset and its recipe point at each other, by name. One direction only
    is the state that rots: a recipe with no preset is a page about nothing, and
    a preset with no recipe is the mute file this project started from.

Nothing here writes. It reports, and exits 1 if anything is FATAL.

The nine roles are read out of `Source/PluginProcessor.cpp` (kStyleRows) rather
than copied into this file: the browser's filter, the path inference and this
check have to agree on what a style is, and three copies would not.
"""

import argparse
import io
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROCESSOR_CPP = os.path.join(ROOT, "Source", "PluginProcessor.cpp")
DEFAULT_PACK = os.path.join(ROOT, "Source", "ai", "presets")
DEFAULT_RECIPES = os.path.join(ROOT, "Source", "ai", "skills", "recipe")

# The budget from _notes/docs/PRESET_PACK_PLAN.md 3.3. preset_read has to carry the
# difference table (9 to 70 entries) and the matrix inside kMaxToolChars, so the
# note cannot be a page.
MAX_NOTE_CHARS = 700

# The one line `preset_list meta:true` shows - the only text a model sees while
# choosing between presets. Longer than this and it is cut mid-sentence.
MAX_FIRST_LINE_CHARS = 60

BACKTICK_TOKEN = re.compile(r"`([A-Za-z_][A-Za-z0-9_]*)`")


class Findings:
    def __init__(self):
        self.items = []

    def add(self, level, where, message):
        self.items.append((level, where, message))

    def fatal(self, where, message):
        self.add("FATAL", where, message)

    def warn(self, where, message):
        self.add("WARN", where, message)

    def info(self, where, message):
        self.add("INFO", where, message)

    def of(self, level):
        return [i for i in self.items if i[0] == level]

    def report(self):
        order = {"FATAL": 0, "WARN": 1, "INFO": 2}
        for level, where, message in sorted(self.items, key=lambda i: order[i[0]]):
            print("%-5s  %-30s %s" % (level, where, message))


# --------------------------------------------------------------------------
# what a style is, read from the engine rather than restated here
# --------------------------------------------------------------------------

def style_rows():
    """The nine roles, in the browser's order, from kStyleRows in the source.

    Brace-matched rather than regexed to the end of the array: the rows are
    one per line today, and a fourth word added to one of them must not break
    this check - the check would then report every preset as unstyled, which
    reads as "nine presets are wrong" rather than "the parser is".
    """
    text = io.open(PROCESSOR_CPP, encoding="utf-8", errors="replace").read()
    anchor = "kStyleRows[][7]"
    start = text.index(anchor)
    start = text.index("{", start)
    depth, i = 0, start
    while i < len(text):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                break
        i += 1
    block = text[start:i + 1]

    roles = []
    for inner in re.finditer(r"\{([^{}]*)\}", block):
        first = re.search(r'"([^"]+)"', inner.group(1))
        if first:
            roles.append(first.group(1))
    return roles


def slug_of(preset_name):
    """`Pad - Slow Bloom` -> `slow_bloom`, the recipe's base name.

    The role prefix is dropped because it is already the folder's job, and two
    files called `pad_slow_bloom` and `slow_bloom` would be the same thing
    spelled twice. Everything else is folded to `[a-z0-9_]`, which is what the
    validator's file-name rule requires anyway.
    """
    tail = preset_name.split(" - ", 1)[1] if " - " in preset_name else preset_name
    return re.sub(r"[^a-z0-9]+", "_", tail.lower()).strip("_")


# --------------------------------------------------------------------------
# the two sides
# --------------------------------------------------------------------------

def preset_files(directories):
    out = []
    for directory in directories:
        if not os.path.isdir(directory):
            continue
        for base, _dirs, names in os.walk(directory):
            for name in sorted(names):
                if name.lower().endswith((".errasynth", ".vital")):
                    out.append(os.path.join(base, name))
    return sorted(out)


def recipe_files(directory):
    if not os.path.isdir(directory):
        return []
    return sorted(os.path.join(directory, n) for n in os.listdir(directory)
                  if n.lower().endswith(".md"))


def frontmatter_field(text, key):
    """One `key: value` line out of a `---` header, or ''."""
    lines = text.split("\n")
    if not lines or lines[0].strip() != "---":
        return ""
    for line in lines[1:]:
        if line.strip() == "---":
            break
        if ":" in line:
            name, value = line.split(":", 1)
            if name.strip() == key:
                return value.strip()
    return ""


def check_preset(path, roles, findings, names):
    where = os.path.basename(path)

    try:
        doc = json.loads(io.open(path, encoding="utf-8").read())
    except Exception as exc:                                   # noqa: BLE001
        findings.fatal(where, "cannot be read as JSON: %s" % exc)
        return None

    if not isinstance(doc, dict) or not isinstance(doc.get("settings"), dict):
        findings.fatal(where, "is not a preset document (no 'settings' object)")
        return None

    stem = os.path.splitext(os.path.basename(path))[0]

    #  `preset_name` is what the browser and `preset list` show, and a save
    #  stamps it from the file name - so a mismatch means the file was renamed
    #  outside the plugin, and the library will show a name that does not
    #  identify the file.
    stated = str(doc.get("preset_name", "")).strip()
    if not stated:
        findings.fatal(where, "has no preset_name")
    elif stated != stem:
        findings.fatal(where, "preset_name is %r but the file is %r"
                       % (stated, stem))

    style = str(doc.get("preset_style", "")).strip()
    if not style:
        #  Not a style hint, not a guess from the name: the AI filters on this
        #  field, so a preset without one is invisible to the only query that
        #  can find it by role.
        findings.fatal(where, "has no preset_style; use one of: %s" % ", ".join(roles))
    elif style not in roles:
        findings.fatal(where, "preset_style %r is not one of: %s"
                       % (style, ", ".join(roles)))

    author = str(doc.get("author", "")).strip()
    if not author:
        findings.warn(where, "has no author - the pack's mark of origin")

    notes = str(doc.get("comments", "")).strip()
    if not notes:
        #  This is the one field the whole pack is for. A preset without it is
        #  the state the project started from: a sound nobody can borrow from.
        findings.fatal(where, "has no comments - `preset_read` would return no notes")
    else:
        if len(notes) > MAX_NOTE_CHARS:
            findings.fatal(where, "comments is %d characters, over the %d the reply "
                                  "budget allows" % (len(notes), MAX_NOTE_CHARS))

        first = notes.split("\n", 1)[0].strip()
        if len(first) > MAX_FIRST_LINE_CHARS:
            findings.warn(where, "the first line is %d characters; preset_list shows "
                                 "at most %d of them"
                           % (len(first), MAX_FIRST_LINE_CHARS))

        if names is not None:
            for token in sorted(set(BACKTICK_TOKEN.findall(notes))):
                if "_" in token and token not in names:
                    findings.warn(where, "notes name `%s`, which is not a parameter"
                                   % token)

    return {"file": path, "name": stated or stem, "style": style,
            "notes": notes, "slug": slug_of(stated or stem)}


def check_recipe(path, findings):
    text = io.open(path, encoding="utf-8").read()
    where = "recipe/" + os.path.basename(path)

    preset = frontmatter_field(text, "preset")
    if not preset:
        findings.fatal(where, "has no `preset:` line - a recipe that does not say "
                              "which preset it is the numbers for cannot be checked")

    if "recipe/" not in text:
        findings.warn(where, "does not point back at itself (\"配方: recipe/<id>\")")

    return {"file": path,
            "slug": os.path.splitext(os.path.basename(path))[0],
            "preset": preset}


# --------------------------------------------------------------------------
# self test
# --------------------------------------------------------------------------
#
# The same rule this project applies to every other checker: one that has never
# been shown a broken input is not a checker. Each case below writes a minimal
# pack to a temp directory, optionally breaks it, and runs this script on it -
# the real command line, not an imported function, so the exit code is the one
# a build would see.

GOOD_NOTE = """慢起的弦乐感铺底，副歌下面垫着不抢人声。听起来是"进来"而不是"响起"。
和弦铺底、需要留白时选它；要一个立刻出现的音头就不是它，去 Lead 或 Pluck。
决定 1: `env_1_attack` 放到接近一秒 —— 起音只交给它，滤波器不参与起音
变体: 要更暗就降 `filter_1_cutoff`
试听: 按住 C3 两秒松开，应该听到慢起、不刺
配方: recipe/slow_bloom（数值在那里，这里不重复）"""


def _pack(tmp, *, style="Pad", name="Pad - Slow Bloom", notes=GOOD_NOTE,
          with_recipe=True, recipe_preset=True, filename=None):
    presets = os.path.join(tmp, "presets")
    recipes = os.path.join(tmp, "recipes")
    os.makedirs(presets, exist_ok=True)
    os.makedirs(recipes, exist_ok=True)

    doc = {"preset_name": name, "preset_style": style, "author": "ErraSynth",
           "comments": notes, "settings": {}}
    #  Named after the preset, because that is what savePreset() stamps:
    #  `vital->setPresetName (out.getFileNameWithoutExtension())`. A pack whose
    #  files and preset_names disagree is the one thing this check exists for.
    io.open(os.path.join(presets, filename or (name + ".errasynth")), "w",
            encoding="utf-8").write(json.dumps(doc, ensure_ascii=False))

    slug = slug_of(name)
    if with_recipe:
        header = ["---", "name: %s" % slug, "type: recipe", "scope: env_1_*"]
        if recipe_preset:
            header.append("preset: %s" % name)
        header += ["when: 需要一个慢起的铺底", "version: 1", "---", "",
                   "配方: recipe/%s" % slug, ""]
        io.open(os.path.join(recipes, slug + ".md"), "w",
                encoding="utf-8").write("\n".join(header))
    return presets, recipes


def self_test():
    import tempfile

    cases = [
        # name, kwargs, should_fail, substrings that must appear
        ("a good pack passes", {}, False, ["INFO"]),
        ("no preset_style", {"style": ""}, True, ["preset_style"]),
        ("a style that is not one of the nine", {"style": "Techno"}, True,
         ["Techno"]),
        ("no recipe for the preset", {"with_recipe": False}, True,
         ["has no recipe"]),
        ("a recipe that does not name its preset", {"recipe_preset": False},
         True, ["preset:"]),
        ("preset_name does not match the file", {"filename": "slow_bloom.errasynth"},
         True, ["preset_name"]),
        ("a note over the budget", {"notes": GOOD_NOTE + "。" * 700}, True,
         ["comments"]),
    ]

    failed = 0
    for label, kwargs, should_fail, expect in cases:
        tmp = tempfile.mkdtemp(prefix="erra-pack-")
        try:
            presets, recipes = _pack(tmp, **kwargs)
            proc = subprocess.run([sys.executable, os.path.abspath(__file__),
                                   "--presets", presets, "--recipes", recipes],
                                  capture_output=True)
            out = (proc.stdout + proc.stderr).decode("utf-8", errors="replace")

            problems = []
            if should_fail and proc.returncode == 0:
                problems.append("exit=0, expected a rejection")
            if not should_fail and proc.returncode != 0:
                problems.append("exit=%d, expected success" % proc.returncode)
            for token in expect:
                if token not in out:
                    problems.append("missing %r" % token)

            if problems:
                failed += 1
                print("FAIL  %-40s %s" % (label, "; ".join(problems)))
                for line in out.strip().splitlines():
                    print("        | %s" % line)
            else:
                first = [l for l in out.splitlines()
                         if l.startswith(("FATAL", "WARN"))]
                print("ok    %-40s %s" % (label, (first[0].strip() if first else "")[:66]))
        finally:
            import shutil
            shutil.rmtree(tmp, ignore_errors=True)

    print()
    print("cases=%d fail=%d" % (len(cases), failed))
    print("RESULT: %s" % ("FAIL" if failed else "PASS"))
    return 1 if failed else 0


# --------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--presets", action="append", metavar="DIR",
                        help="a directory of our own presets (repeatable); "
                             "default %s" % os.path.relpath(DEFAULT_PACK, ROOT))
    parser.add_argument("--recipes", metavar="DIR", default=DEFAULT_RECIPES,
                        help="the recipe directory; default %s"
                             % os.path.relpath(DEFAULT_RECIPES, ROOT))
    parser.add_argument("--params", action="store_true",
                        help="also check the backticked names in a preset's notes "
                             "against the engine's parameter table (needs the "
                             "engine source)")
    parser.add_argument("--self-test", action="store_true",
                        help="run this checker against a set of deliberately "
                             "broken packs and exit")
    args = parser.parse_args()

    if args.self_test:
        return self_test()

    findings = Findings()

    try:
        roles = style_rows()
    except Exception as exc:                                   # noqa: BLE001
        findings.fatal("PluginProcessor.cpp", "cannot read kStyleRows: %s" % exc)
        findings.report()
        return 1

    if len(roles) != 9:
        findings.fatal("PluginProcessor.cpp", "kStyleRows holds %d roles, expected 9"
                       % len(roles))

    names = None
    if args.params:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        try:
            import param_coverage
            names = param_coverage.engine_names()
        except Exception as exc:                               # noqa: BLE001
            findings.warn("--params", "cannot read the engine parameter table: %s" % exc)

    directories = args.presets or [DEFAULT_PACK]
    presets = [p for p in (check_preset(f, roles, findings, names)
                           for f in preset_files(directories)) if p]
    recipes = [check_recipe(f, findings) for f in recipe_files(args.recipes)]

    if not presets:
        findings.info("presets", "none found in %s - nothing to pair yet"
                      % ", ".join(os.path.relpath(d, ROOT) for d in directories))

    #  The pairing, both ways. Not an if-and-only-if by accident: a preset with
    #  no recipe has no numbers anywhere (they would live only in the binary the
    #  preset is), and a recipe with no preset describes a sound the plugin does
    #  not ship.
    preset_slugs = {p["slug"]: p for p in presets}
    recipe_slugs = {r["slug"]: r for r in recipes}

    for slug, preset in sorted(preset_slugs.items()):
        if slug not in recipe_slugs:
            findings.fatal(os.path.basename(preset["file"]),
                           "has no recipe - expected recipe/%s.md with its numbers"
                           % slug)

    for slug, recipe in sorted(recipe_slugs.items()):
        if slug not in preset_slugs:
            findings.fatal("recipe/" + os.path.basename(recipe["file"]),
                           "has no preset - expected a %r preset in the pack"
                           % slug.replace("_", " "))
            continue

        stated = recipe["preset"]
        actual = preset_slugs[slug]["name"]
        if stated and stated != actual:
            findings.fatal("recipe/" + os.path.basename(recipe["file"]),
                           "names preset %r, but %r has that slug"
                           % (stated, actual))

    for preset in presets:
        expected = "recipe/%s" % preset["slug"]
        if expected not in preset["notes"] and preset["slug"] in recipe_slugs:
            findings.warn(os.path.basename(preset["file"]),
                          "notes do not point at %s" % expected)

    findings.info("preset pack", "%d preset(s), %d recipe(s)"
                  % (len(presets), len(recipes)))
    findings.report()

    if findings.of("FATAL"):
        print("\n%d problem(s) found - the pack is not shippable."
              % len(findings.of("FATAL")))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
