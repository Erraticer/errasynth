"""Show the validator a set of deliberately broken documents and hold it to them.

    python tools/verify_agent_docs.py

Why this exists: `tools/validate_agent_docs.py` is the thing that is supposed to
stop a bad document from shipping, and for a while the only evidence about it was
that it printed OK on four good files. A check that has never been shown a broken
input is not a check.

It caught two of its own fixtures doing that on the first run: one was stopped by
the manifest rules before it ever reached the check it was aimed at, and one
deleted an optional field and so asserted nothing. Both read as passes.

Each fixture is a mutation of a real copy of Source/ai in a temp directory, run
through the real command line (`--root <tmp>`), and asserted on both the exit
code and the words in the report. Nothing here touches the working tree.
"""

import io
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
REAL_AI = os.path.join(ROOT, "Source", "ai")
VALIDATOR = os.path.join(ROOT, "tools", "validate_agent_docs.py")
PY = sys.executable


# --------------------------------------------------------------------------
# helpers to mutate a fixture tree
# --------------------------------------------------------------------------

def read(path):
    return io.open(path, encoding="utf-8").read()


def write(path, text):
    io.open(path, "w", encoding="utf-8", newline="\n").write(text)


def edit(path, old, new, count=1):
    text = read(path)
    if old not in text:
        raise AssertionError("fixture bug: %r not found in %s" % (old, path))
    write(path, text.replace(old, new, count))


def add_file(tree, rel, text):
    path = os.path.join(tree, "Source", "ai", rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    write(path, text)


def add_manifest_entry(tree, entry):
    import json
    path = os.path.join(tree, "Source", "ai", "agent_manifest.json")
    data = json.loads(read(path))
    data["docs"].append(entry)
    write(path, json.dumps(data, indent=2, ensure_ascii=False) + "\n")


def drop_manifest_entry(tree, doc_id):
    import json
    path = os.path.join(tree, "Source", "ai", "agent_manifest.json")
    data = json.loads(read(path))
    data["docs"] = [d for d in data["docs"] if d.get("id") != doc_id]
    write(path, json.dumps(data, indent=2, ensure_ascii=False) + "\n")


def manifest_entry(tree, doc_id):
    import json
    path = os.path.join(tree, "Source", "ai", "agent_manifest.json")
    for entry in json.loads(read(path))["docs"]:
        if entry.get("id") == doc_id:
            return entry
    raise AssertionError("fixture bug: %s is not in the shipped manifest" % doc_id)


def markdown(*, name, doc_type, when="某个时候", scope=None, body="正文。", version=1):
    lines = ["---", "name: %s" % name, "type: %s" % doc_type]
    if scope is not None:
        lines.append("scope: %s" % scope)
    if when is not None:
        lines.append("when: %s" % when)
    lines.append("version: %s" % version)
    lines += ["---", "", body, ""]
    return "\n".join(lines)


# --------------------------------------------------------------------------
# the fixtures
#
# Each returns nothing and mutates the tree. `expect` is the substring list that
# has to appear in the report; `absent` is what must not.
# --------------------------------------------------------------------------

def fx_good(tree):
    pass


def fx_hyphenated_filename(tree):
    add_file(tree, "skills/howto/make-a-bell.md",
             markdown(name="make-a-bell", doc_type="howto"))
    add_manifest_entry(tree, {"id": "make-a-bell",
                              "file": "skills/howto/make-a-bell.md",
                              "type": "howto", "scope": []})


def fx_duplicate_basename(tree):
    # reference/oscillators.md already exists and the directory is dropped when
    # the BinaryData symbol is derived, so both files want `oscillators_md`. The
    # manifest entry has to be there too, or the file/manifest rule fires first
    # and this never reaches the collision check.
    add_file(tree, "skills/howto/oscillators.md",
             markdown(name="oscillators", doc_type="howto"))
    add_manifest_entry(tree, {"id": "oscillators",
                              "file": "skills/howto/oscillators.md",
                              "type": "howto", "scope": []})


def fx_body_too_long(tree):
    path = os.path.join(tree, "Source/ai/skills/howto/make_a_pad.md")
    if not os.path.isfile(path):
        raise AssertionError("fixture bug: %s is not in the shipped tree" % path)
    pad = "这是一段用来把正文撑过上限的句子。" * 400
    write(path, read(path) + "\n" + pad + "\n")


def fx_file_not_in_manifest(tree):
    add_file(tree, "skills/recipe/warm_pad.md",
             markdown(name="warm_pad", doc_type="recipe", scope="filter_1_*"))


def fx_manifest_entry_without_file(tree):
    os.remove(os.path.join(tree, "Source/ai/skills/explanation/modulation.md"))


def fx_missing_when(tree):
    edit(os.path.join(tree, "Source/ai/skills/howto/make_a_pad.md"),
         "when:", "note:")


def fx_reference_without_scope(tree):
    entry = manifest_entry(tree, "oscillators")
    assert entry.get("scope"), "fixture bug: oscillators should ship a scope"
    import json
    path = os.path.join(tree, "Source/ai/agent_manifest.json")
    data = json.loads(read(path))
    for d in data["docs"]:
        if d["id"] == "oscillators":
            d.pop("scope", None)
    write(path, json.dumps(data, indent=2, ensure_ascii=False) + "\n")


def fx_type_does_not_match_directory(tree):
    path = os.path.join(tree, "Source/ai/skills/explanation/modulation.md")
    edit(path, "type: explanation", "type: howto")


def fx_name_is_not_the_basename(tree):
    edit(os.path.join(tree, "Source/ai/skills/howto/make_a_pad.md"),
         "name: make_a_pad", "name: make_a_pluck")


def fx_persona_missing(tree):
    os.remove(os.path.join(tree, "Source/ai/prompts/system.md"))
    drop_manifest_entry(tree, "system")


def fx_duplicate_manifest_listing(tree):
    entry = dict(manifest_entry(tree, "make_a_pad"))
    add_manifest_entry(tree, entry)


def fx_version_not_an_integer(tree):
    # `version` is optional, so the fixture has to leave it present and make it
    # the wrong kind of thing. Deleting the line tests nothing - that was the
    # first version of this fixture, and it passed a validator that rejects
    # neither an absent version nor a non-numeric one.
    import re
    path = os.path.join(tree, "Source/ai/skills/howto/make_a_pad.md")
    text, count = re.subn(r"(?m)^version:.*$", "version: one", read(path))
    if count == 0:
        raise AssertionError("fixture bug: make_a_pad.md has no version line")
    write(path, text)


def fx_scope_disagrees_with_header(tree):
    import json
    path = os.path.join(tree, "Source/ai/agent_manifest.json")
    data = json.loads(read(path))
    for d in data["docs"]:
        if d["id"] == "oscillators":
            d["scope"] = ["not_a_real_prefix_*"]
    write(path, json.dumps(data, indent=2, ensure_ascii=False) + "\n")


def fx_typo_in_a_parameter_name(tree):
    # `--params` only. A backticked name that is close to a real one but is not
    # one has to be reported, with the real name suggested.
    add_file(tree, "skills/recipe/broken_osc.md",
             markdown(name="broken_osc", doc_type="recipe", scope="osc_1_*",
                      body="把 `osc_1_pitc` 调到 0，再听。"))
    add_manifest_entry(tree, {"id": "broken_osc",
                              "file": "skills/recipe/broken_osc.md",
                              "type": "recipe", "scope": ["osc_1_*"]})


def fx_legitimate_names_are_not_reported(tree):
    # The other half of the same check: sources (`env_3`) and slot placeholders
    # (`modulation_N_amount`) are named like controls and are not controls. An
    # exemption written too loosely swallows real typos, so both halves of this
    # pair have to be nailed down.
    add_file(tree, "skills/recipe/legit.md",
             markdown(name="legit", doc_type="recipe", scope="filter_1_*",
                      body="用 `env_3` 去调 `filter_1_cutoff`，"
                           "或者按 `modulation_N_amount` 统一描述所有槽。"))
    add_manifest_entry(tree, {"id": "legit",
                              "file": "skills/recipe/legit.md",
                              "type": "recipe", "scope": ["filter_1_*"]})


def fx_value_out_of_range(tree):
    # `--params` only. A recipe is the one document type whose job is numbers,
    # and the value is read from the engine's own table rather than written
    # here: a fixture that hard-codes 17 stops testing anything the day the
    # range changes, and it would look like a pass.
    import param_coverage
    _lo, hi, _default = param_coverage.engine_ranges()["osc_1_unison_voices"]
    add_file(tree, "skills/recipe/broken_value.md",
             markdown(name="broken_value", doc_type="recipe", scope="osc_1_*",
                      body="`osc_1_unison_voices` %d。\n" % (int(hi) + 1)))
    add_manifest_entry(tree, {"id": "broken_value",
                              "file": "skills/recipe/broken_value.md",
                              "type": "recipe", "scope": ["osc_1_*"]})


def fx_value_is_the_default(tree):
    # The other half of the same check. Writing the default down says nothing
    # about the sound and reads as if it were a decision - a warning, not a
    # rejection, because it is not wrong, only useless.
    import param_coverage
    _lo, _hi, default = param_coverage.engine_ranges()["reverb_dry_wet"]
    add_file(tree, "skills/recipe/default_value.md",
             markdown(name="default_value", doc_type="recipe", scope="reverb_*",
                      body="`reverb_dry_wet` %g。\n" % default))
    add_manifest_entry(tree, {"id": "default_value",
                              "file": "skills/recipe/default_value.md",
                              "type": "recipe", "scope": ["reverb_*"]})


FIXTURES = [
    # name, mutate, params?, should_fail, expected substrings, forbidden substrings
    ("a good tree passes", fx_good, False, False,
     ["INFO", "documents + persona"], ["FATAL"]),
    ("hyphen in the file name", fx_hyphenated_filename, False, True,
     ["FATAL", "make-a-bell"], []),
    ("two files, one BinaryData symbol", fx_duplicate_basename, False, True,
     ["FATAL", "oscillators_md"], []),
    ("body over the 4000 character line", fx_body_too_long, False, True,
     ["FATAL", "make_a_pad"], []),
    ("a file the manifest never heard of", fx_file_not_in_manifest, False, True,
     ["FATAL", "warm_pad"], []),
    ("a manifest line with no file", fx_manifest_entry_without_file, False, True,
     ["FATAL", "modulation"], []),
    ("a skill with no `when`", fx_missing_when, False, True,
     ["FATAL", "make_a_pad", "when"], []),
    ("a reference with no `scope`", fx_reference_without_scope, False, True,
     ["FATAL", "oscillators", "scope"], []),
    ("type says howto, folder says explanation", fx_type_does_not_match_directory,
     False, True, ["FATAL", "modulation"], []),
    ("name that is not the file name", fx_name_is_not_the_basename, False, True,
     ["FATAL", "make_a_pad"], []),
    ("no persona at all", fx_persona_missing, False, True,
     ["FATAL", "persona"], []),
    ("the same document listed twice", fx_duplicate_manifest_listing, False, True,
     ["FATAL", "make_a_pad"], []),
    ("a `version` that is not a number", fx_version_not_an_integer, False, True,
     ["FATAL", "make_a_pad"], []),
    ("scope disagrees with the header", fx_scope_disagrees_with_header, False,
     True, ["FATAL", "oscillators"], []),
    # The --params pair. A warning is not a rejection, so this one succeeds while
    # still having to say the right thing - hence should_fail=False for both.
    ("a typo in a parameter name", fx_typo_in_a_parameter_name, True, False,
     ["WARN", "osc_1_pitc"], []),
    ("sources and slot placeholders are not typos",
     fx_legitimate_names_are_not_reported, True, False,
     ["INFO"], ["WARN"]),
    # The value half of --params: a recipe is a list of numbers, and until this
    # pair existed nothing looked at any of them.
    ("a recipe value outside the control's range", fx_value_out_of_range, True,
     True, ["FATAL", "osc_1_unison_voices", "outside"], []),
    ("a recipe value that is just the default", fx_value_is_the_default, True,
     False, ["WARN", "reverb_dry_wet", "default value"], []),
]


def main():
    if not os.path.isdir(REAL_AI):
        print("no %s to build fixtures from" % REAL_AI)
        return 2

    passed = failed = 0
    for name, mutate, use_params, should_fail, expect, absent in FIXTURES:
        tree = tempfile.mkdtemp(prefix="erra-docs-fx-")
        try:
            dst = os.path.join(tree, "Source", "ai")
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copytree(REAL_AI, dst)

            try:
                mutate(tree)
            except AssertionError as exc:
                print("FAIL  %-40s fixture bug: %s" % (name, exc))
                failed += 1
                continue

            argv = [PY, VALIDATOR, "--root", tree]
            if use_params:
                argv.append("--params")
            proc = subprocess.run(argv, capture_output=True)
            out = (proc.stdout + proc.stderr).decode("utf-8", errors="replace")

            problems = []
            if should_fail and proc.returncode == 0:
                problems.append("exit=0, expected a rejection")
            if not should_fail and proc.returncode != 0:
                problems.append("exit=%d, expected success" % proc.returncode)
            for token in expect:
                if token not in out:
                    problems.append("missing %r" % token)
            for token in absent:
                if token in out:
                    problems.append("unexpected %r" % token)

            if problems:
                failed += 1
                print("FAIL  %-40s %s" % (name, "; ".join(problems)))
                for line in out.strip().splitlines():
                    print("        | %s" % line)
            else:
                passed += 1
                first = [l for l in out.splitlines() if l.startswith("FATAL")
                         or l.startswith("WARN")]
                print("ok    %-40s %s" % (name, (first[0].strip() if first else "")[:70]))
        finally:
            shutil.rmtree(tree, ignore_errors=True)

    print()
    print("fixtures=%d pass=%d fail=%d" % (len(FIXTURES), passed, failed))
    if failed:
        print("RESULT: FAIL")
        return 1
    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
