#!/usr/bin/env python3
"""Which engine parameters does the editor's layout actually name?

The editor generates every control from the engine's parameter table, and
`PanelLayouts.h` supplies the half the table lacks - the grouping. Anything the
layouts do not name still gets a cell, in a trailing "MORE" group, so a layout
change can never lose a control. That safety net is also a blind spot: nobody
notices what lands in it, because it is drawn at the bottom of the VOICE page
where the only sign is a very long row of knobs.

This reads both sides and prints the difference. Run it with no arguments:

    python tools/param_coverage.py

Three things it can tell you that the running plugin cannot:

  * what is in MORE right now, by name - so "move X to its own panel" starts from
    a list rather than from squinting at a screenshot;
  * which names a layout asks for that the engine does not have - a typo in a
    group is silent at runtime, and the cell it should have produced simply is
    not there;
  * a per-panel census, which is what a layout change has to be checked against.

It parses the engine rather than asking it, so it runs without a build and
without the plugin being open. When the engine gains a parameter the parser does
not recognise, it says so (see `--verbose`) instead of quietly reporting a
smaller total.

THE ONE THING IT GETS WRONG OFFLINE, and why `--live` exists. The engine's
parameter *table* is not its *control map*. Measured on 0.4.0 after the S4
module slots: the table holds 872 names and a running engine has 850 controls -
the two numbers `scripts/_acceptance.py` asserts as WANT_ENGINE_PARAMS /
WANT_CONTROLS (they were 808 / 786 before S4 appended 64 module-slot parameters
and 64 matching controls; the 22-name gap is the same either way). The map is
filled by the modules the engine actually constructs, so a table entry whose
module this build never instantiates is a name that exists on paper and nowhere
else. That is why most of what this tool reports as "DRAWN IN MORE" other than
`user_mod_*` - 64 of the 86 at the time of writing - is never created, and the
group it would land in is empty on screen while the report says otherwise. Worse, a layout naming one of
them looks fine here - the name is in the table - while producing an empty group
at runtime, which is the exact failure this tool claims to catch.

`--live` connects to a running instance (see tools/errasynth_client.py) and does
the whole report against its control set instead, which is the only honest
denominator. Run it as

    python tools/param_coverage.py --live

It needs the plugin open and nothing else; expect the MORE count to drop by
about twenty when you add the flag, because that is the size of the gap.

A SECOND BLIND SPOT, fixed 2026-10-04. `EDITOR` used to be defined here and
never read, so the editor's own hand-written claims - the controls drawn *on* a
picture rather than listed in a layout, which only `ErraSynthEditor.cpp` names -
were invisible. Every one of them was reported as living in MORE, which is how
`osc_N_view_2d` spent three months documented as a known false positive, and
how the filter strip's model/style pair came to be reported as a duplicate
while the claim that removes the duplicate was being written. See
`editor_claim()`. With it parsed, `--live` on 0.4.0 reports MORE 0.

A THIRD BLIND SPOT, fixed 2026-10-10. The user-module rack's 64 slots are
claimed from a nested loop through a function - `claimed.insert
(osui::userModSlotName (pos, slot))` - and that is neither of the two shapes
`editor_claim()` reads, so the report kept listing them as MORE long after the
editor had stopped letting them fall through: 64 dials that read 0 and control
nothing, on the page a user opens SETTINGS to find. `user_mod_claim()` reads the
spelling out of that function's body and the two counts out of the constants
that hold them, so a rename moves the census with it instead of going stale.
With it, `--live` is 0 again on a rack with nothing loaded - which is what the
panel being gone looks like from this side of the screen.

A FOURTH BLIND SPOT, fixed 2026-10-14. Nine of the ten effect layouts stopped
naming their dry/wet: every pedal draws its mix as a bar on its own face beside
the picture, so the detail band was drawing a second control for a parameter the
card already had. The claim moved into `fxpedals::claimedParams()`, which builds
it from the same table that holds the bar's parameter name - and `layout_claim()`
cannot see a name that is in a table rather than in a `withPrefix` call, so nine
controls went back to being reported as MORE. See `pedal_face_claim()`.
"""

import argparse
import io
import os
import re
import sys

# The engine, not the fork: this is the table the parameter names come from.
VITAL = os.environ.get("VITAL_SRC", "D:/vital")
PARAMS_CPP = os.path.join(VITAL, "src", "common", "synth_parameters.cpp")
LAYOUTS   = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                         "..", "Source", "ui", "PanelLayouts.h")
EDITOR    = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                         "..", "Source", "ui", "ErraSynthEditor.cpp")
# The user-module rack: whose slots the editor claims from a nested loop, and
# where the two counts and the spelling of those names live. Read, never copied
# - see user_mod_claim().
USER_MODS = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                         "..", "Source", "ui", "UserModulesPage.h")
USER_RACK = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                         "..", "Source", "usermod", "wasm_module_chain.h")
# The pedal faces: whose mix bar is a control the layouts do not name. See
# pedal_face_claim().
PEDALS = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                      "..", "Source", "ui", "FxPedals.h")

# The indexed groups' sizes, from synth_constants.h. Named here rather than
# parsed because they are also the numbers the panels are built from, and a
# mismatch shows up as a wrong census rather than as a crash.
ENVELOPES, LFOS, RANDOM_LFOS, OSCILLATORS, FILTERS = 6, 8, 4, 3, 2
MAX_MODULATIONS = 64

ARRAYS = ["parameter_list", "env_parameter_list", "lfo_parameter_list",
          "random_lfo_parameter_list", "filter_parameter_list",
          "osc_parameter_list", "mod_parameter_list"]


def read(path):
    return io.open(path, encoding="utf-8", newline="").read()


def array_body(text, name):
    """The initialiser of `const ValueDetails ...::<name>[] = { ... };`."""
    start = text.index("%s[] = {" % name)
    start = text.index("{", start)
    depth, i = 0, start
    while i < len(text):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
        i += 1
    raise ValueError("unterminated initialiser for %s" % name)


ENTRY = re.compile(r"\{\s*\"([a-z0-9_]+)\"")


def engine_names():
    """Every control name the engine registers, as a set.

    Not a regex for `getControls()`: the map is filled from the ValueDetails
    tables, and the indexed ones are stamped out by addParameterGroup() with the
    index prepended, so the names have to be reconstructed the same way.
    """
    text = read(PARAMS_CPP)
    names = set()

    def bodies(name):
        return ENTRY.findall(array_body(text, name))

    names |= set(bodies("parameter_list"))

    for n in range(1, ENVELOPES + 1):
        names |= {"env_%d_%s" % (n, t) for t in bodies("env_parameter_list")}
    for n in range(1, LFOS + 1):
        names |= {"lfo_%d_%s" % (n, t) for t in bodies("lfo_parameter_list")}
    for n in range(1, RANDOM_LFOS + 1):
        names |= {"random_%d_%s" % (n, t) for t in bodies("random_lfo_parameter_list")}
    for n in range(1, OSCILLATORS + 1):
        names |= {"osc_%d_%s" % (n, t) for t in bodies("osc_parameter_list")}
    for n in range(1, FILTERS + 1):
        names |= {"filter_%d_%s" % (n, t) for t in bodies("filter_parameter_list")}
    names |= {"filter_fx_%s" % t for t in bodies("filter_parameter_list")}
    for n in range(1, MAX_MODULATIONS + 1):
        names |= {"modulation_%d_%s" % (n, t) for t in bodies("mod_parameter_list")}

    return names


# The same table entries carry the range as well: { "name", version, min, max,
# default, ... }.  Read with the four fields it needs rather than ENTRY's
# name-only match, because a name is not enough to answer "is this number
# possible on this control" - which is the whole of what a recipe's values have
# to be held to.
ENTRY_RANGE = re.compile(
    r"\{\s*\"([a-z0-9_]+)\"\s*,\s*0x[0-9A-Fa-f]+\s*,"
    r"\s*([-+]?[0-9]+(?:\.[0-9]*)?(?:[eE][-+]?[0-9]+)?)[fF]?\s*,"
    r"\s*([-+]?[0-9]+(?:\.[0-9]*)?(?:[eE][-+]?[0-9]+)?)[fF]?\s*,"
    r"\s*([-+]?[0-9]+(?:\.[0-9]*)?(?:[eE][-+]?[0-9]+)?)[fF]?\s*,")


def engine_ranges():
    """Every control the engine registers, as name -> (min, max, default).

    Rebuilt exactly as engine_names() does, off the same tables: the two must
    agree on which names exist, or a value on a name that passes the name check
    would silently go unqualified here.

    The numbers are the engine's display domain - the same one a preset stores
    and `set` takes - so a document's value can be compared to them directly,
    with no unit conversion.  Measured on Default.errasynth: 197 of its 204
    parseable values match these defaults to within 2%, and the 7 that do not
    are controls whose home is not the default (mpe_enabled is 0 there, 1 here).
    """
    text = read(PARAMS_CPP)
    out = {}

    def add(prefix, name):
        for m in ENTRY_RANGE.finditer(array_body(text, name)):
            out[prefix + m.group(1)] = (float(m.group(2)),
                                        float(m.group(3)),
                                        float(m.group(4)))

    add("", "parameter_list")

    for n in range(1, ENVELOPES + 1):
        add("env_%d_" % n, "env_parameter_list")
    for n in range(1, LFOS + 1):
        add("lfo_%d_" % n, "lfo_parameter_list")
    for n in range(1, RANDOM_LFOS + 1):
        add("random_%d_" % n, "random_lfo_parameter_list")
    for n in range(1, OSCILLATORS + 1):
        add("osc_%d_" % n, "osc_parameter_list")
    for n in range(1, FILTERS + 1):
        add("filter_%d_" % n, "filter_parameter_list")
    add("filter_fx_", "filter_parameter_list")
    for n in range(1, MAX_MODULATIONS + 1):
        add("modulation_%d_" % n, "mod_parameter_list")

    return out


FUNC = re.compile(r"inline Layout\s+(\w+)\s*\([^)]*\)\s*\n?\s*\{")
WITH_PREFIX = re.compile(r"withPrefix\s*\(\s*([A-Za-z_]\w*|\"[^\"]*\")\s*,\s*\{([^}]*)\}",
                         re.S)
QUOTED = re.compile(r'"([a-z0-9_]+)"')
LOCAL_P = re.compile(r'const std::string p = "([a-z_]+)"\s*;')
COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)


def uncommented(text):
    """The file without its prose.

    Not cosmetic: the header comment explains the problem by quoting real
    parameter names - "it lists \"destination\" next to \"detune power\"" - and a
    parser that reads those as claims reports three permanent ghosts and hides
    the fact that the file is otherwise fine.
    """
    return COMMENT.sub(lambda m: " " * (m.end() - m.start()), text)


def bodies_of(text):
    """(name, body) for each layout function, brace-matched."""
    out = []
    for m in FUNC.finditer(text):
        start = text.index("{", m.end() - 1)
        depth, i = 0, start
        while i < len(text):
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
                if depth == 0:
                    out.append((m.group(1), text[start:i + 1]))
                    break
            i += 1
    return out


COLSPEC = re.compile(r"inline ColumnSpec\s+(\w+)\s*\([^)]*\)\s*\n?\s*\{")
TRAIN = re.compile(r"std::vector<ColumnSpec>\s+sourceColumns\s*\([^)]*\)\s*\n?\s*\{(.*?)\n\s*\}",
                   re.S)
CALL = re.compile(r"\b(\w+)\s*\(\s*(\d*)\s*\)")
TAB_PREFIX = re.compile(r'\{\s*"[^"]*"\s*,\s*"([a-z0-9_]+_)"\s*\}')


def train_claim(text, claimed):
    """Claim the source train's ColumnSpec rows under the prefix each column
    stamps on them.

    The train is the one layout that does NOT write its rows through
    withPrefix(): they sit bare in the ColumnSpec and
    ModuleColumn::buildRows stamps the prefix on at build time (PanelLayouts.h
    says as much at oscColumn). This parser did not reproduce that stamping, so
    every row was read as a literal name - "transpose" rather than
    "osc_1_transpose" - matched nothing in the engine, and the whole train came
    out as living in MORE.

    The prefix is read from the same place the column takes it: the tab list
    for a merged column, the factory's own name plus its call index otherwise.
    """
    src = TRAIN.search(text)
    if src is None:
        return
    factories = {}
    for m in COLSPEC.finditer(text):
        start = text.index("{", m.end() - 1)
        depth, i = 0, start
        while i < len(text):
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
                if depth == 0:
                    factories[m.group(1)] = text[start:i + 1]
                    break
            i += 1

    for call, arg in CALL.findall(src.group(1)):
        if call not in factories:
            continue
        body = factories[call]
        tabs = TAB_PREFIX.findall(body)
        if tabs:
            prefixes = tabs
        else:
            stem = call[:-len("Column")] if call.endswith("Column") else call
            stem = re.sub(r"(?<!^)(?=[A-Z])", "_", stem).lower()
            prefixes = ["%s_%s_" % (stem, arg) if arg else "%s_" % stem]

        for pre in prefixes:
            for tail in QUOTED.findall(body):
                # A trailing underscore is a prefix rather than a parameter,
                # and `on` / `<stem>_on` is the enable switch the panel builds
                # itself. Tested exactly: "spectral_unison" ends in "on" and is
                # a perfectly ordinary knob.
                if tail.endswith("_") or tail == "on" or tail.endswith("_on"):
                    continue
                # A routing name - the filter's input chips carry
                # "osc_1_destination" and friends - is not a row of this
                # column; mixLayout() claims it. Stamping the column's prefix
                # on it would invent a name and then report the layout as
                # naming a control the engine lacks. Tested on the suffix
                # rather than on the prefix: "filter_input" and "random_phase"
                # are ordinary rows and also start with a module word.
                if tail.endswith("_destination"):
                    continue
                claimed.setdefault(pre + tail, set()).add(call)


# What the editor claims by hand, which is the half of the picture
# PanelLayouts.h cannot see. Two controls are drawn *on* a picture rather than
# listed in a layout - WaveView's view badge, and the filter pair's model/style
# strip - so the editor names them itself, in claimed.insert() calls that no
# layout function contains.
#
# Until this was parsed the report counted all of them as landing in MORE, which
# is how `osc_N_view_2d` came to be reported as a duplicate for a control that
# has exactly one home (the 0.4.0 report, "osc 3 ..."). The filter strip's
# model/style pair then repeated the same false positive, and the report denied
# a claim the code plainly makes - so a tool advertised as the honest
# denominator was quietly wrong about the one thing it is for.
#
# Only the two shapes the editor actually writes are understood: a counted loop
# that stamps 1..N into a stem+tail pair, and a bare literal. It stays this
# small on purpose - a general C++ parser would be a second place to be wrong.
LOOP_CLAIM = re.compile(
    r"for\s*\(\s*int\s+i\s*=\s*(\d+)\s*;\s*i\s*<=\s*(\d+)\s*;\s*\+\+i\s*\)\s*"
    r"(?:\{(.*?)\}|([^;{}]*;))", re.S)
STEM_CLAIM = re.compile(
    r'claimed\.insert\s*\(\s*"([^"]*)"\s*\+\s*std::to_string\s*\(\s*i\s*\)\s*'
    r'\+\s*"([^"]*)"\s*\)')
PLAIN_CLAIM = re.compile(r'claimed\.insert\s*\(\s*"([^"]+)"\s*\)\s*;')


def editor_claim(text, claimed):
    """Expand the editor's hand-written claims into the name set."""
    for lo, hi, braced, bare in LOOP_CLAIM.findall(text):
        for stem, tail in STEM_CLAIM.findall(braced or bare):
            for i in range(int(lo), int(hi) + 1):
                claimed.setdefault("%s%d%s" % (stem, i, tail), set()).add("editor")

    for name in PLAIN_CLAIM.findall(text):
        claimed.setdefault(name, set()).add("editor")


# --- the user-module rack's slots -------------------------------------------
#
# A third claim shape, and the reason this has more prose than code: the editor
# claims these 64 names from a *nested* loop through a *function*
#
#     for (int pos = 0; pos < WasmModuleChain::kMaxModules; ++pos)
#       for (int slot = 0; slot < kUserModSlotsPerPosition; ++slot)
#         claimed.insert (osui::userModSlotName (pos, slot));
#
# which is neither a `"stem" + std::to_string(i) + "tail"` pair (STEM_CLAIM) nor
# a bare literal (PLAIN_CLAIM). Unread, the report went on listing 64 parameters
# the editor *does* claim as landing in MORE - at every module count, from the
# one tool whose whole point is being the honest denominator. The rack is the
# only thing the loop claims, so this is a named exception rather than a C++
# parser: the two regexes below stay the two shapes they always were.
#
# Nothing is copied. The counts come out of the constants that hold them
# (WasmModuleChain::kMaxModules, kUserModSlotsPerPosition) and the spelling out
# of userModSlotName()'s own body, so renaming a slot or resizing the rack moves
# the report with it. If either moves out of the shapes below, the caller is
# told rather than handed a silently wrong census.
USER_MOD_CALL = re.compile(r'claimed\.insert\s*\(\s*(?:osui::)?userModSlotName\s*\(')
USER_MOD_FN = re.compile(
    r'userModSlotName\s*\([^)]*\)[^{]*\{\s*return\s*"([^"]*)"'
    r'\s*\+\s*std::to_string\s*\(\s*position\s*\+\s*1\s*\)'
    r'\s*\+\s*"([^"]*)"'
    r'\s*\+\s*std::to_string\s*\(\s*paramIndex\s*\+\s*1\s*\)', re.S)
USER_MOD_POSITIONS = re.compile(r'kMaxModules\s*=\s*(\d+)')
USER_MOD_SLOTS = re.compile(r'kUserModSlotsPerPosition\s*=\s*(\d+)')


def user_mod_claim(claimed, unknown):
    """The rack's slots, expanded from the code that spells them.

    A no-op unless the editor still claims them, so removing the claim removes
    this without a second edit here.
    """
    if not USER_MOD_CALL.search(uncommented(read(EDITOR))):
        return

    fn = USER_MOD_FN.search(uncommented(read(USER_MODS)))
    positions = USER_MOD_POSITIONS.search(uncommented(read(USER_RACK)))
    slots = USER_MOD_SLOTS.search(uncommented(read(USER_MODS)))

    if not (fn and positions and slots):
        unknown.add("user_mod_*: claimed by the editor, but its spelling or size "
                    "moved out of the shapes this tool reads - the report will "
                    "over-count them as MORE")
        return

    stem, mid = fn.group(1), fn.group(2)
    for pos in range(1, int(positions.group(1)) + 1):
        for slot in range(1, int(slots.group(1)) + 1):
            name = "%s%d%s%d" % (stem, pos, mid, slot)
            claimed.setdefault(name, set()).add("editor")


# A PedalSpec row: the accent is the marker, because it appears once per pedal
# and nowhere else in the file. After it come the Layout function and then the
# face's mix - a name, or `nullptr` for the equalizer, which has no such
# parameter and gets a fixed bar instead.
PEDAL_ROW = re.compile(r'kAccent\w+\s*,\s*(\w+Layout)\s*,\s*(nullptr|"[a-z0-9_]+")')
PEDALS_EXPECTED = 10


def pedal_face_claim(claimed, unknown):
    """The face mix bars, which the effect layouts deliberately stopped naming.

    Read out of the table rather than listed here, so the claim and the bar
    cannot come apart: `fxpedals::claimedParams()` walks the same rows, and a
    pedal renamed or added moves both at once.

    The count is checked rather than assumed. A row shape this regex stops
    matching would be silent otherwise - the report would simply go back to
    calling those controls MORE, which is the exact failure the paragraph about
    this blind spot describes.
    """
    rows = PEDAL_ROW.findall(uncommented(read(PEDALS)))
    if len(rows) != PEDALS_EXPECTED:
        unknown.add("fxpedals::pedalSpecs: read %d rows, expected %d - the "
                    "table moved out of the shape this tool reads, so the face "
                    "mix bars will be over-counted as MORE"
                    % (len(rows), PEDALS_EXPECTED))
        return

    for _layout, mix in rows:
        if mix != "nullptr":
            claimed.setdefault(mix.strip('"'), set()).add("fxpedals faces")


# What the local `p` (or the `prefix` argument) expands to. The effect layouts
# all hold a literal; the indexed ones build it from their index argument.
def prefixes_for(func, arg, local_p):
    if arg == "prefix":
        return ["filter_1_", "filter_2_", "filter_fx_"]
    if arg.startswith('"'):
        return [arg.strip('"')]
    if arg != "p":
        return []

    if func in ("oscLayout", "displayLayout"):
        return ["osc_%d_" % n for n in range(1, OSCILLATORS + 1)]
    if func == "sampleLayout":
        return ["sample_"]
    if func == "envLayout":
        return ["env_%d_" % n for n in range(1, ENVELOPES + 1)]
    if func == "lfoLayout":
        return ["lfo_%d_" % n for n in range(1, LFOS + 1)]
    if func == "randomLayout":
        return ["random_%d_" % n for n in range(1, RANDOM_LFOS + 1)]
    if local_p:
        return [local_p]
    return []


# Tails that filterLayout's `prefix` expansion must not apply to `filter_fx_`.
# The group is behind a flag the parser does not evaluate, and the reason the
# flag exists is a fact about the engine rather than about the layout file: only
# filters 1 and 2 can be fed from each other, so `filter_fx_filter_input` is one
# of the twenty-two names the parameter table has and the control map does not.
# Declared here the same way the group sizes are - a constant that a wrong value
# shows up as a wrong census, not as a crash.
NOT_FOR_FX = {"filter_input"}


def layout_claim():
    """(name -> the layout functions that name it) for the layout file."""
    text = uncommented(read(LAYOUTS))
    claimed = {}
    unknown = set()

    for func, body in bodies_of(text):
        local_p = LOCAL_P.search(body)
        local_p = local_p.group(1) if local_p else None

        for m in WITH_PREFIX.finditer(body):
            pres = prefixes_for(func, m.group(1), local_p)
            if not pres:
                unknown.add("%s(%s)" % (func, m.group(1)))
                continue
            for pre in pres:
                for tail in QUOTED.findall(m.group(2)):
                    if func == "filterLayout" and pre == "filter_fx_" and tail in NOT_FOR_FX:
                        continue
                    claimed.setdefault(pre + tail, set()).add(func)

        # Names written out in full, outside any withPrefix() call. A trailing
        # underscore means a prefix rather than a parameter - the `p` locals
        # themselves end up here otherwise, and `osc_` is not a control.
        rest = WITH_PREFIX.sub("", body)
        for name in QUOTED.findall(rest):
            if not name.endswith("_"):
                claimed.setdefault(name, set()).add(func)

    train_claim(text, claimed)
    editor_claim(uncommented(read(EDITOR)), claimed)
    user_mod_claim(claimed, unknown)
    pedal_face_claim(claimed, unknown)

    return claimed, unknown


def on_params():
    """The per-panel power switches, named by the editor at addPanel()."""
    return {
        "osc_%d_on" % n for n in range(1, OSCILLATORS + 1)
    } | {
        "sample_on", "filter_fx_on",
        "distortion_on", "chorus_on", "flanger_on", "phaser_on",
        "compressor_on", "eq_on", "delay_on", "reverb_on",
        "frequency_shifter_on",
    } | {
        "filter_%d_on" % n for n in range(1, FILTERS + 1)
    }


def runtime_names(port=None, pid=None):
    """The control names a running instance actually has.

    The second half of the offline report's blind spot. Worth the round trip:
    the difference between "the layout forgot a control" and "the layout named a
    control that does not exist" is invisible in the source, because both come
    out of the same 807-name table.
    """
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import errasynth_client as client

    with client.connect(port=port, pid=pid) as c:
        info = c.hello()
        return {p["name"] for p in c.schema()}, info


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--verbose", "-v", action="store_true",
                    help="also list the engine names, grouped by family")
    ap.add_argument("--live", action="store_true",
                    help="report against the control set of a running instance "
                         "instead of the parameter table (needs the plugin open)")
    ap.add_argument("--port", type=int, help="with --live: talk to this port")
    ap.add_argument("--pid", type=int, help="with --live: talk to this pid")
    args = ap.parse_args()

    engine = engine_names()
    live = None
    if args.live:
        try:
            live, info = runtime_names(port=args.port, pid=args.pid)
        except Exception as e:                      # noqa: BLE001 - report, never trace
            print("--live: no instance answered (%s)" % e)
            print("        start the standalone, or drop --live for the offline "
                  "report - which counts %d names of which about twenty do not "
                  "exist at runtime." % len(engine))
            return 2

        # Everything downstream is measured against what the engine builds, so
        # the report and the screen agree.
        engine = live

    claimed, unknown = layout_claim()
    switches = on_params()

    # The matrix page claims these, so they are drawn - just nowhere near the
    # panel they drive. Counting them as unfiled would bury the answer under
    # three hundred lines of bookkeeping.
    matrix = {n for n in engine if n.startswith("modulation_")}

    leftover = sorted(n for n in engine
                      if n not in claimed and n not in switches and n not in matrix)

    print("engine control set     %4d%s" % (len(engine),
                                            "   (running instance)" if live else ""))
    print("named by layouts       %4d" % len(set(claimed) & engine))
    print("panel on/off switches  %4d" % len(switches & engine))
    print("modulation matrix      %4d" % len(matrix))
    print("----")
    print("DRAWN IN 'MORE'        %4d" % len(leftover))

    if unknown:
        print("\nlayouts the parser does not follow (their names are missing "
              "from the count above):")
        for u in sorted(unknown):
            print("   ", u)

    # A name the table has and the running engine does not. Only computable with
    # --live, and the reason the offline MORE figure cannot be trusted.
    if live is not None:
        table_only = sorted(engine_names() - live)
        if table_only:
            print("\nin the parameter table, never created by this build (%d) - "
                  "a layout naming one of these draws an empty group:"
                  % len(table_only))
            for n in table_only:
                named = "  <-- NAMED BY A LAYOUT" if n in claimed else ""
                print("    %-34s%s" % (n, named))

    ghost = sorted(n for n in claimed if n not in engine)
    if ghost:
        print("\nnamed by a layout, absent from the control set - these cells "
              "are silently missing at runtime:")
        for n in ghost:
            print("    %-34s (%s)" % (n, ", ".join(sorted(claimed[n]))))

    if leftover:
        print("\nwhat lands in MORE:")
        families = {}
        for n in leftover:
            families.setdefault(n.split("_")[0], []).append(n)
        for fam in sorted(families):
            names = families[fam]
            print("  %-14s %2d   %s" % (fam, len(names), ", ".join(names)))
    else:
        print("\nnothing lands in MORE - every control this build has is named "
              "by a layout or a page.")

    if args.verbose:
        print("\nall engine names:")
        for n in sorted(engine):
            print("   ", n)

    return 0


if __name__ == "__main__":
    sys.exit(main())
