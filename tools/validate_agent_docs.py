#!/usr/bin/env python3
"""Check the AI agent's knowledge files before they are compiled in.

The agent's playbooks live as Markdown under `Source/ai/prompts/` (the persona)
and `Source/ai/skills/` (the reference docs, how-tos, recipes and explanations),
listed in `Source/ai/agent_manifest.json`. They are compiled into the plugin
with `juce_add_binary_data`, which is why the naming rules below are hard
constraints rather than style advice:

  * the symbol name is built from the *file name*, so two files with the same
    base name collide even when they sit in different folders
    (`reference/filters.md` and `howto/filters.md` -> both `filters_md`);
  * everything outside `[A-Za-z0-9_]` is deleted after spaces and dots become
    underscores, so `modulation-cookbook.md` and `modulationcookbook.md` collide
    too.

Both are silent at build time and confusing at run time, so they are checked
here, and CMake runs this script before it compiles.

Run it with no arguments:

    python tools/validate_agent_docs.py

Exit status is 1 if anything FATAL was found. WARN findings do not fail.

Optional, and off by default: `--params` additionally checks that every
parameter name written in backticks in a document really exists in the engine's
parameter table (parsed out of the engine source by `tools/param_coverage.py`,
so no build is needed), and that every value a *recipe* attaches to a name that
way is inside the control's range. This is the drift check described in
`docs/AI_AGENT_KNOWLEDGE.md` section 6; the `scope`-validity and coverage steps
land with it later. It is opt-in so that a fresh checkout without the engine
source still validates.
"""

import argparse
import io
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
AGENT_DIR = os.path.join(ROOT, "Source", "ai")
MANIFEST_PATH = os.path.join(AGENT_DIR, "agent_manifest.json")


def configure(root):
    """Point the whole validator at another checkout or fixture tree.

    Only --root uses this, and the fixture test is the reason it exists: a
    validator that has never been shown a broken document is a validator nobody
    has any evidence about. Everything below reads these three names at call
    time rather than binding them as default arguments, so this is enough.
    """
    global ROOT, AGENT_DIR, MANIFEST_PATH
    ROOT = os.path.abspath(root)
    AGENT_DIR = os.path.join(ROOT, "Source", "ai")
    MANIFEST_PATH = os.path.join(AGENT_DIR, "agent_manifest.json")

# The persona is one file and is not a skill; it is still in the manifest so
# that "what ships" has a single source.
PERSONA_TYPE = "prompt"
PERSONA_NAME = "system"
PERSONA_DIR = "prompts"

# Sub-folder each document type lives in, under Source/ai/.
TYPE_DIRS = {
    "reference": "skills/reference",
    "howto": "skills/howto",
    "recipe": "skills/recipe",
    "explanation": "skills/explanation",
    PERSONA_TYPE: PERSONA_DIR,
}

# Types whose job is to name parameters, and which therefore have to say which
# parameter family they own.
TYPES_NEEDING_SCOPE = ("reference", "recipe")

# A document is returned to the model as a single tool result, and tool results
# are cut at kMaxToolChars (16000) in AiPage.h. This limit leaves the whole
# result inside that budget with room for the JSON wrapper.
MAX_BODY_CHARS = 4000

# The persona goes to the front of every request instead of into a tool result,
# so it is not competing with the tool-result budget - but it is paid for on
# every single call, which is the tighter constraint in practice.
MAX_PERSONA_CHARS = 6000

FILENAME_RE = re.compile(r"^[a-z0-9_]+\.md$")
BACKTICK_TOKEN = re.compile(r"`([A-Za-z_][A-Za-z0-9_]*)`")


# --------------------------------------------------------------------------
# findings
# --------------------------------------------------------------------------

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
            print("%-5s  %-34s %s" % (level, where, message))


# --------------------------------------------------------------------------
# the JUCE symbol rule and the manifest, shared with gen_agent_embedded.py
# --------------------------------------------------------------------------

def symbol_for(rel_path):
    """The BinaryData symbol `juce_add_binary_data` will invent for a file.

    From CMakeLists.txt: spaces and dots become underscores and every other
    character outside [A-Za-z0-9_] is deleted. Only the base name is used -
    the directory is dropped - which is the whole reason base names must be
    unique across prompts/ and skills/.
    """
    base = os.path.basename(rel_path)
    mapped = base.replace(" ", "_").replace(".", "_")
    return re.sub(r"[^A-Za-z0-9_]", "", mapped)


def load_manifest(path=MANIFEST_PATH):
    with io.open(path, encoding="utf-8") as handle:
        return json.load(handle)


# --------------------------------------------------------------------------
# frontmatter
# --------------------------------------------------------------------------
#
# Deliberately a hand-written YAML-lite reader rather than a YAML dependency:
# the C++ side (Source/ai/AgentKnowledge.h) parses the same shape with the same
# rules, and both only ever need `key: value` lines. The two implementations
# have to agree, so the rules are stated once here and repeated there.

def split_frontmatter(text):
    """(fields, body) or (None, None) when the file has no `---` header."""
    lines = text.split("\n")
    if not lines or lines[0].strip() != "---":
        return None, None
    for i in range(1, len(lines)):
        if lines[i].strip() == "---":
            fields = {}
            for raw in lines[1:i]:
                line = raw.strip()
                if not line or line.startswith("#"):
                    continue
                if ":" not in line:
                    continue
                key, value = line.split(":", 1)
                fields[key.strip()] = value.strip()
            body = "\n".join(lines[i + 1:])
            return fields, body.lstrip("\n")
    return None, None


def split_scope(value):
    """`scope: a_*, b_*` -> ['a_', 'b_'].

    A trailing `*` is allowed and means nothing - every entry is a prefix
    either way. It is accepted because `osc_1_*` reads as a family where
    `osc_1_` reads as a typo waiting to happen. `[]` and `[a, b]` are accepted
    too, so that a document with no scope can say `scope: []` rather than
    leaving the line out and looking like an oversight.
    """
    value = (value or "").strip()
    if value.startswith("[") and value.endswith("]"):
        value = value[1:-1]
    out = []
    for piece in value.split(","):
        piece = piece.strip()
        if piece:
            out.append(piece[:-1] if piece.endswith("*") else piece)
    return out


def parse_doc(rel_path, text):
    """Everything the validator checks about one document, or None if the
    header is missing (the caller reports that)."""
    fields, body = split_frontmatter(text)
    if fields is None:
        return None
    return {
        "file": rel_path,
        "name": fields.get("name", ""),
        "type": fields.get("type", ""),
        "when": fields.get("when", ""),
        "tools": fields.get("tools", ""),
        "scope": split_scope(fields.get("scope", "")),
        "version": fields.get("version", ""),
        "body": body,
    }


# --------------------------------------------------------------------------
# checks
# --------------------------------------------------------------------------

def md_files_in(directory):
    """Every .md under `directory`, as paths relative to Source/ai."""
    out = []
    for base, _dirs, names in os.walk(directory):
        for name in names:
            if name.lower().endswith(".md"):
                out.append(os.path.relpath(os.path.join(base, name), AGENT_DIR)
                           .replace(os.sep, "/"))
    return sorted(out)


def check_files(found, findings):
    """Naming rules, and manifest <-> files in both directions."""
    manifest = {}
    try:
        # Called with the module global rather than relying on load_manifest's
        # default: a default argument binds at def time, so it would keep
        # pointing at whichever tree was configured when this file was imported.
        # That is exactly the kind of thing that makes --root silently validate
        # the wrong tree.
        manifest = load_manifest(MANIFEST_PATH)
    except Exception as exc:                                   # noqa: BLE001
        findings.fatal("agent_manifest.json", "cannot be read: %s" % exc)
        return manifest, {}

    entries = manifest.get("docs")
    if not isinstance(entries, list):
        findings.fatal("agent_manifest.json", "has no 'docs' list")
        return manifest, {}

    listed = set()
    parsed = {}

    for entry in entries:
        rel = entry.get("file", "")
        ident = entry.get("id", "")
        where = ident or rel or "(entry)"

        if not rel:
            findings.fatal(where, "manifest entry has no 'file'")
            continue

        if rel in listed:
            findings.fatal(where, "'%s' is listed twice in the manifest" % rel)
        listed.add(rel)

        if not FILENAME_RE.match(os.path.basename(rel)):
            findings.fatal(where,
                           "'%s' must be lower-case [a-z0-9_] and end in .md - "
                           "CMake deletes anything else from the symbol name"
                           % os.path.basename(rel))

        if not ident:
            findings.fatal(rel, "manifest entry has no 'id'")
        elif ident != os.path.basename(rel)[:-3]:
            findings.fatal(where, "'id' does not match the file name ('%s')"
                           % os.path.basename(rel)[:-3])

        full = os.path.join(AGENT_DIR, rel)
        if not os.path.exists(full):
            findings.fatal(where, "manifest lists '%s' but the file is missing" % rel)
            continue

        with io.open(full, encoding="utf-8") as handle:
            doc = parse_doc(rel, handle.read())
        if doc is None:
            findings.fatal(where, "has no '---' frontmatter header")
            continue
        # Kept so check_docs can compare the two places the same facts are
        # written down. A manifest that disagrees with its document is worse
        # than no manifest, because the index is built from one and the drift
        # check reads the other.
        doc["manifest_type"] = entry.get("type", "")
        doc["manifest_scope"] = split_scope(",".join(entry.get("scope", [])
                                                     if isinstance(entry.get("scope"), list)
                                                     else []))
        parsed[rel] = doc

    for rel in found:
        if rel not in listed:
            findings.fatal(rel, "exists but is not in agent_manifest.json "
                                "- add a line for it, or the index will not see it")

    # Two different paths can share a symbol, because juce_add_binary_data
    # throws the directory away.
    by_symbol = {}
    for rel in found:
        by_symbol.setdefault(symbol_for(rel), []).append(rel)
    for symbol, files in sorted(by_symbol.items()):
        if len(files) > 1:
            findings.fatal("symbol %s" % symbol,
                           "collides: %s - base names must be unique across "
                           "prompts/ and skills/" % " and ".join(sorted(files)))

    # The persona has to exist: without it the agent has no instructions.
    persona = os.path.join(AGENT_DIR, PERSONA_DIR, PERSONA_NAME + ".md")
    if not os.path.exists(persona):
        findings.fatal("prompts/%s.md" % PERSONA_NAME,
                       "the persona file is missing - the agent would have no "
                       "instructions at all")

    return manifest, parsed


def check_docs(parsed, findings):
    for rel in sorted(parsed):
        doc = parsed[rel]
        where = doc["name"] or rel
        base = os.path.basename(rel)[:-3]

        if doc["name"] != base:
            findings.fatal(where, "'name: %s' does not match the file name '%s'"
                           % (doc["name"] or "(missing)", base))

        if doc["type"] not in TYPE_DIRS:
            findings.fatal(where, "'type: %s' is not one of %s"
                           % (doc["type"] or "(missing)", ", ".join(sorted(TYPE_DIRS))))
            continue

        expected_dir = TYPE_DIRS[doc["type"]]
        actual_dir = os.path.dirname(rel)
        if actual_dir != expected_dir:
            findings.fatal(where, "type '%s' belongs in %s/, not %s/"
                           % (doc["type"], expected_dir, actual_dir or "."))

        if doc["type"] == PERSONA_TYPE:
            if doc["name"] != PERSONA_NAME:
                findings.fatal(where, "the only '%s' document allowed is '%s'"
                               % (PERSONA_TYPE, PERSONA_NAME))
        elif not doc["when"]:
            findings.fatal(where, "needs a 'when:' line - it is the only thing "
                                  "the model sees in the index, so a document "
                                  "without one can never be loaded")

        if doc["type"] in TYPES_NEEDING_SCOPE and not doc["scope"]:
            findings.fatal(where, "type '%s' needs a 'scope:' - it is what the "
                                  "drift check uses to tell you this document "
                                  "went stale" % doc["type"])

        # The manifest and the header repeat each other deliberately - the index
        # is built from the manifest, the drift check reads the header - so they
        # have to be held equal or the two will disagree the first time somebody
        # edits only one.
        if doc.get("manifest_type") and doc["manifest_type"] != doc["type"]:
            findings.fatal(where, "the manifest says type '%s' and the header says "
                                  "'%s'" % (doc["manifest_type"], doc["type"]))
        if doc["scope"] or doc.get("manifest_scope"):
            header_scope = sorted(doc["scope"])
            manifest_scope = sorted(doc.get("manifest_scope") or [])
            if header_scope != manifest_scope:
                findings.fatal(where, "scope differs between the manifest (%s) and "
                                      "the header (%s)"
                               % (", ".join(manifest_scope) or "none",
                                  ", ".join(header_scope) or "none"))

        if doc["version"] and not doc["version"].isdigit():
            findings.fatal(where, "'version: %s' is not an integer" % doc["version"])

        body = doc["body"] or ""
        limit = MAX_PERSONA_CHARS if doc["type"] == PERSONA_TYPE else MAX_BODY_CHARS
        if len(body) > limit:
            findings.fatal(where, "body is %d characters, over the %d limit - %s"
                           % (len(body), limit,
                              "tighten it, it is paid for on every call"
                              if doc["type"] == PERSONA_TYPE
                              else "split it into two documents"))
        if not body.strip():
            findings.warn(where, "has an empty body")


def check_param_references(parsed, findings):
    """Every `name` in backticks that looks like a parameter must exist.

    Off unless asked for: it needs the engine source, and this script has to
    keep working in a checkout that does not have it.
    """
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    try:
        import param_coverage
        names = param_coverage.engine_names()
    except Exception as exc:                                   # noqa: BLE001
        findings.warn("--params", "cannot read the engine parameter table: %s" % exc)
        return

    # Names that are tools or sources rather than controls, so a backticked
    # mention of one is not a claim about the parameter table.
    not_parameters = {
        "list", "get", "set", "set_many", "reset", "mod_connect", "mod_disconnect",
        "mod_list", "lfo_shape", "mod_curve", "note_on", "note_off", "sound_off", "preset", "preset_list",
        "preset_load", "library_list", "library_wavetables", "library_wavetable_load",
        "library_preset_read", "generate_sample", "load_skill",
        "note", "velocity", "aftertouch", "lift", "slide", "mod_wheel",
        "pitch_wheel", "stereo", "note_in_octave", "random", "key_track",
    }

    # A modulation source is named like a parameter but is not one: env_3 is a
    # generator, env_3_attack is the control. Prose written for a human names
    # both, so both have to pass.
    source_name = re.compile(r"^(env|lfo|random|macro_control)_\d+$")

    # `modulation_N_amount` is how the documentation talks about every slot at
    # once. Read it as slot 1 rather than reporting it as a typo.
    placeholder = re.compile(r"^([a-z0-9_]+)_N_([a-z0-9_]+)$")

    def is_known(token):
        if token in names or token in not_parameters:
            return True
        if source_name.match(token):
            return True
        substituted = placeholder.match(token)
        return bool(substituted) and ("%s_1_%s" % substituted.groups()) in names

    for rel in sorted(parsed):
        doc = parsed[rel]
        for token in sorted(set(BACKTICK_TOKEN.findall(doc["body"] or ""))):
            if is_known(token):
                continue
            # Only complain about things shaped like a control: family_suffix.
            if "_" not in token:
                continue
            if not any(token.startswith(p) for p in
                       ("osc_", "env_", "lfo_", "random_", "filter_", "modulation_",
                        "sample_", "distortion_", "chorus_", "phaser_", "flanger_",
                        "eq_", "compressor_", "delay_", "reverb_", "macro_control_",
                        "frequency_shifter_", "portamento_", "voice_")):
                continue
            findings.warn(rel, "`%s` is not a parameter" % token)


# --------------------------------------------------------------------------
# values
# --------------------------------------------------------------------------
#
# A recipe's whole job is a list of numbers, and until this existed nothing
# looked at them. `check_param_references` answers "does this name exist"; a
# value of 900 on a control that stops at 136 reads exactly as plausible as 90,
# and the document that says it ships. AGENT_DOC_AUTHORING.md promised this
# check ("值可对照范围校验") long before there was one.
#
# The notation is the one the guide tells recipe writers to use - a backticked
# control name followed by the number it is to be set to:
#
#     `filter_1_cutoff` 60
#
# Only that shape is read, so a sentence that mentions a number for another
# reason ("cut the tail by half") is not mistaken for a claim about a control.
# A number carrying a unit (`900Hz`, `20%`) is deliberately skipped rather than
# argued with: the engine's domain for a cutoff is a note number, not hertz, and
# a checker that reported every correct sentence as out of range would be turned
# off within a week.
VALUE_CLAIM = re.compile(
    r"`([A-Za-z_][A-Za-z0-9_]*)`\s*(?:=|:|→|->)?\s*([-+]?\d+(?:\.\d+)?)([%A-Za-z]?)")


def check_values(parsed, findings, ranges=None, names=None):
    """Every `` `name` number `` in a recipe must be inside that control's range.

    Recipes only. A reference states a range rather than a setting, and a howto
    states steps, so neither is making a claim this can judge.
    """
    if ranges is None or names is None:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        try:
            import param_coverage
            if ranges is None:
                ranges = param_coverage.engine_ranges()
            if names is None:
                names = param_coverage.engine_names()
        except Exception as exc:                               # noqa: BLE001
            findings.warn("--params", "cannot read the engine parameter ranges: %s" % exc)
            return

    unchecked = []
    checked = 0

    for rel in sorted(parsed):
        doc = parsed[rel]
        if doc["type"] != "recipe":
            continue

        for name, number, unit in VALUE_CLAIM.findall(doc["body"] or ""):
            if unit and (unit == "%" or unit.isalpha()):
                continue                       # a different domain, see above

            if name not in names:
                continue                       # a typo, and the name check says so

            bounds = ranges.get(name)
            if bounds is None:
                # The control exists but its range is written as an expression
                # in the engine's own table, so there is no number to compare
                # against. Counted, not guessed at - and reported at the end,
                # because a value nobody checked must not look like a value
                # that passed.
                unchecked.append((rel, name))
                continue

            checked += 1
            lo, hi, default = bounds
            value = float(number)

            if value < lo - 1e-9 or value > hi + 1e-9:
                findings.fatal(rel, "`%s` %s is outside %g..%g"
                               % (name, number, lo, hi))
            elif abs(value - default) <= max(1e-6, abs(default) * 0.02):
                findings.warn(rel, "`%s` %s is the default value - the line says "
                                   "nothing" % (name, number))

    if checked:
        findings.info("values", "%d value(s) checked against the engine's ranges" % checked)

    if unchecked:
        names = sorted({n for _rel, n in unchecked})
        shown = ", ".join(names[:6]) + (", ..." if len(names) > 6 else "")
        findings.info("values", "%d value(s) could not be checked (%s): the engine's "
                                "table states their range as an expression, so there "
                                "is no number to compare against"
                      % (len(unchecked), shown))


# --------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--params", action="store_true",
                        help="also check backticked parameter names against the "
                             "engine's parameter table (needs the engine source)")
    parser.add_argument("--write-symbols", metavar="PATH",
                        help="write the file list and symbols as JSON and exit - "
                             "used by gen_agent_embedded.py")
    parser.add_argument("--root", metavar="PATH",
                        help="validate another tree instead of this checkout "
                             "(expects <root>/Source/ai/); used by the fixture "
                             "test in tools/verify_agent_docs.py")
    args = parser.parse_args()

    if args.root:
        configure(args.root)

    findings = Findings()
    found = md_files_in(AGENT_DIR)
    manifest, parsed = check_files(found, findings)
    check_docs(parsed, findings)
    if args.params:
        check_param_references(parsed, findings)
        check_values(parsed, findings)

    if args.write_symbols:
        table = [{"id": os.path.basename(rel)[:-3],
                  "file": rel,
                  "symbol": symbol_for(rel),
                  "type": parsed[rel]["type"] if rel in parsed else ""}
                 for rel in found]
        with io.open(args.write_symbols, "w", encoding="utf-8") as handle:
            json.dump({"version": manifest.get("version", 1), "docs": table},
                      handle, indent=2, ensure_ascii=False)
        return 0

    doc_count = len([r for r in parsed if parsed[r]["type"] != PERSONA_TYPE])
    findings.info("agent docs", "%d documents + persona" % doc_count)
    findings.report()

    fatals = findings.of("FATAL")
    if fatals:
        print("\n%d problem(s) found - the knowledge files will not build."
              % len(fatals))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
