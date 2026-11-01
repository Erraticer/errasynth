"""Does every rejection from the control port tell the caller what to do next?

    python tools/errasynth_name_probe.py        (LIVE_EXE=<path> for another build)

Three separate faults are pinned here, and they were one story to the user:

  1. "slot" meant two different numbers. mod_connect answered `index: 0` for the
     first connection, the trace card printed `slot 0`, and mod_curve counts from
     1 - so a caller that copied the number rewrote the neighbouring link. Both
     numbers are in the reply now, the card prints the one that is safe to pass
     back, and mod_curve takes either.

  2. One name, two rules. `get` and `set` accept the display name ("Filter 1
     Cutoff") as well as the engine name ("filter_1_cutoff"); `mod` compared raw
     strings, so a destination copied out of a control reply was refused by
     mod_set with "no such connection" - which reads as "that link is gone". The
     same fold also makes "reverb_mix" resolve to reverb_dry_wet, whose display
     name is "Reverb Mix": the caller identifier-ised a label it had just read.

  3. A rejection that names nothing. "unknown control: reverb_mix" cost a whole
     round trip to answer; `reset prefix=filtre_` answered `{"reset": 0}` - a
     successful reset of nothing - and is the one form of this that silently
     leaves the sound wrong.

Nothing here needs a model: the control port is the only place these answers are
visible from outside the editor.

usage: errasynth_name_probe.py      (PROBE_EXE / LIVE_EXE to point at a build)
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import errasynth_client as osx                    # noqa: E402  (path set above)

RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CANDIDATES = [os.path.join(t, RELEASE) for t in (r"C:\osb", r"D:\osb-ws_agent-preset")]
EXE = os.environ.get("LIVE_EXE") or os.environ.get("PROBE_EXE") or next(
    (c for c in CANDIDATES if os.path.exists(c)), CANDIDATES[0])

# A throwaway store for both preferences and the AI session: this probe presses
# controls and resets families, and it must not touch the user's own settings.
settings_dir = tempfile.mkdtemp(prefix="errasynth_name_settings_")
session_dir = tempfile.mkdtemp(prefix="errasynth_name_sessions_")

env = dict(os.environ)
env["ERRA_SYNTH_SETTINGS_DIR"] = settings_dir
env["ERRA_AI_SESSION_DIR"] = session_dir

print("exe: %s" % EXE)
ed = subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                      env=env, cwd=HERE)
print("editor pid %d" % ed.pid)

card = os.path.join(osx.instance_dir(), "%d.json" % ed.pid)
port = 0
deadline = time.time() + 240
while time.time() < deadline:
    time.sleep(1.0)
    if port == 0 and os.path.exists(card):
        try:
            with open(card, encoding="utf-8") as fh:
                port = int(json.load(fh)["port"])
        except Exception:                         # noqa: BLE001
            port = 0
    if port:
        break

if port == 0:
    ed.terminate()
    print("!! the control port never came up")
    sys.exit(1)

print("control port %d" % port)


def call(**request):
    return osx._talk(port, request, timeout=15.0)


fails = []
total = [0]


def check(label, ok, detail):
    total[0] += 1
    print(("  PASS  " if ok else "  FAIL  ") + label + "   " + detail)
    if not ok:
        fails.append(label)


def error_of(reply):
    return str(reply.get("error", ""))


# ---- 1. one connection, and the two numbers it answers with ----------------
#
# env_1 -> filter_1_cutoff is the pair every later check names, so it is made
# once and identified from the reply rather than assumed.
made = call(cmd="mod", action="connect", source="env_1", destination="filter_1_cutoff")
slot = made.get("slot")
index = made.get("index")
check("mod_connect answers with both slot and index",
      isinstance(slot, int) and isinstance(index, int),
      "reply=%s" % json.dumps(made)[:140])
check("and they are the same connection counted two ways",
      isinstance(slot, int) and isinstance(index, int) and slot == index + 1,
      "slot=%s index=%s" % (slot, index))

listed = call(cmd="mod", action="list")
entries = listed.get("connections") or []
mine = [e for e in entries if e.get("destination") == "filter_1_cutoff"]
check("mod_list reports the same slot for it",
      bool(mine) and mine[0].get("slot") == slot and mine[0].get("index") == index,
      "entry=%s" % json.dumps(mine[0])[:140] if mine else "not listed")

# The old failure: the card printed the 0-based index, the caller passed it as a
# slot, and the curve of the neighbouring connection changed instead.
by_slot = call(cmd="mod", action="curve", op="get", slot=slot)
check("mod_curve names it by slot", by_slot.get("slot") == slot,
      "reply slot=%s" % by_slot.get("slot"))

by_index = call(cmd="mod", action="curve", op="get", index=index)
check("mod_curve also takes the 0-based index", by_index.get("slot") == slot,
      "index %s -> slot %s" % (index, by_index.get("slot")))

# ---- 2. one name rule ------------------------------------------------------
#
# "Reverb Mix" is reverb_dry_wet's display name. A caller that treats a label as
# an identifier writes "reverb_mix", which used to be unknown - one underscore
# away from an answer that existed all along.
folded = call(cmd="get", name="reverb_mix")
check("reverb_mix resolves to the control whose label is 'Reverb Mix'",
      folded.get("ok") is not False and folded.get("name") == "reverb_dry_wet",
      "reply=%s" % json.dumps(folded)[:140])

# And the other spelling of the same thing: a destination copied from a control
# reply is the display name, and mod_set used to refuse it while set accepted it.
by_label = call(cmd="mod", action="set", source="env_1",
                destination="Filter 1 Cutoff", amount=0.6)
check("mod_set accepts the display name that get/set already accepted",
      by_label.get("ok") is not False and by_label.get("slot") == slot,
      "reply=%s" % json.dumps(by_label)[:160])

# ---- 3. a rejection that names the answer ---------------------------------
typo = call(cmd="mod", action="set", source="env_1",
            destination="filter_1_cutof", amount=0.6)
typo_err = error_of(typo)
check("a misspelt destination names the connections that exist",
      "no such connection" in typo_err and "the matrix holds" in typo_err
          and "filter_1_cutoff" in typo_err,
      "error=%s" % typo_err[:180])

bad_slot = call(cmd="mod", action="curve", op="get", slot=99)
bad_slot_err = error_of(bad_slot)
check("an empty slot says how many there are",
      "slot 99" in bad_slot_err and "the matrix holds" in bad_slot_err,
      "error=%s" % bad_slot_err[:160])

bad_ctrl = call(cmd="get", name="filter_1_cutof")
bad_ctrl_err = error_of(bad_ctrl)
check("an unknown control suggests the nearest one",
      "unknown control" in bad_ctrl_err and "filter_1_cutoff" in bad_ctrl_err,
      "error=%s" % bad_ctrl_err[:160])

bad_src = call(cmd="mod", action="connect", source="env_9",
               destination="filter_1_cutoff")
bad_src_err = error_of(bad_src)
check("an unknown modulation source suggests the nearest one",
      "unknown modulation source" in bad_src_err and "did you mean" in bad_src_err,
      "error=%s" % bad_src_err[:160])

# The value-label path is the third place a caller's spelling fails. "Ping Pong"
# is the label; "pingpong" is what an identifier-iser writes.
bad_label = call(cmd="set", name="delay_style", label="pingpong")
bad_label_err = error_of(bad_label)
check("a wrong enum label lists the labels it could have been",
      "no such value label" in bad_label_err and "Ping Pong" in bad_label_err,
      "error=%s" % bad_label_err[:200])

# ---- 4. a reset that matched nothing is not a success ---------------------
#
# This is the one that changes nothing and says it worked, so the next thing the
# user hears is the old sound.
bad_prefix = call(cmd="reset", prefix="filtre_")
check("reset with a misspelt prefix fails instead of resetting nothing",
      bad_prefix.get("ok") is False and "reset" not in bad_prefix,
      "reply=%s" % json.dumps(bad_prefix)[:160])

bad_name = call(cmd="reset", name="filter_1_cutof")
check("reset by an unknown name fails",
      bad_name.get("ok") is False, "reply=%s" % json.dumps(bad_name)[:160])

# ...and the working form is still a working form, or the two checks above would
# pass on a build where reset had simply been broken.
good = call(cmd="reset", prefix="filter_1_")
check("a prefix that does match still resets",
      good.get("ok") is not False and (good.get("reset") or 0) > 0,
      "reply=%s" % json.dumps(good)[:120])

# ---- 5. one word, one meaning: the library names -------------------------
#
# Everything above is a caller's spelling being refused. This is the same fault
# one level up, and it was measured rather than guessed: in a real session a
# model asked preset_list for `library: "serum"` and got `matched: 0` in the
# same reply as a `roots` block saying 3623. It stopped trusting the filter and
# went on to guess four paths that did not exist - `Match/pluck16.vital` twice,
# `Match/abstract_spark.vital`, `pluck16.vital` - which is what a 41.7% failure
# rate on library_preset_read looks like from the inside.
#
# Two causes, two doors: `preset` compared the root name with `==` (lower case
# in the tool description, "Serum" from the scan), and the `library` command
# compared it against lower-case literals only (so "Serum" answered "has no
# folder" - a library the caller had just been shown). Neither is a distinction
# anyone wants: a root is identified by which folder it is.
serum_lower = call(cmd="preset", action="list", library="serum", limit=1)
serum_exact = call(cmd="preset", action="list", library="Serum", limit=1)
serum_upper = call(cmd="preset", action="list", library="SERUM", limit=1)

hits = {"lower": serum_lower.get("matched") or 0,
        "exact": serum_exact.get("matched") or 0,
        "upper": serum_upper.get("matched") or 0}
check("a library name hits whatever its case",
      hits["lower"] > 0 and hits["exact"] > 0 and hits["upper"] > 0,
      "matched lower=%d exact=%d upper=%d" % (hits["lower"], hits["exact"], hits["upper"]))
check("and all three spellings reach the same library",
      hits["lower"] == hits["exact"] == hits["upper"] and hits["exact"] > 0,
      "matched=%s" % hits)

# The second root, so that the fix cannot be a special case for one name.
vital_lower = call(cmd="preset", action="list", library="vital", limit=1)
vital_exact = call(cmd="preset", action="list", library="Vital", limit=1)
check("the same rule covers the other root",
      (vital_lower.get("matched") or 0) > 0
          and vital_lower.get("matched") == vital_exact.get("matched"),
      "matched lower=%s exact=%s" % (vital_lower.get("matched"), vital_exact.get("matched")))

# The other door. "Serum" is the spelling preset_list prints in `roots` and in
# every `name` it hands back, so it is the one a caller is likeliest to pass -
# and it was the one this command refused.
lib_upper = call(cmd="library", action="list", library="Serum")
check("the library door answers the spelling the listing hands out",
      lib_upper.get("ok") is not False and not error_of(lib_upper),
      "reply=%s" % json.dumps(lib_upper)[:150])

# ...and the lower-case spelling keeps working, because it is what the tool
# description says and what every earlier caller wrote.
lib_lower = call(cmd="library", action="list", library="serum")
check("and keeps the spelling every earlier caller used",
      lib_lower.get("ok") is not False and not error_of(lib_lower),
      "reply=%s" % json.dumps(lib_lower)[:150])

# The counter-check: ignoring case must not become ignoring the argument. A root
# that does not exist has to fail, and has to name what was asked.
lib_bogus = call(cmd="library", action="list", library="nope")
check("a library that does not exist still fails, naming what was asked",
      lib_bogus.get("ok") is False and "nope" in error_of(lib_bogus),
      "error=%s" % error_of(lib_bogus)[:140])

# ---- 6. the two fields `list` prints, crossed -----------------------------
#
# `list` prints `name` without an extension and `path` with one. A caller that
# knows it is looking at a file therefore writes the display name plus the
# extension its sibling field just showed:
#
#     "Serum/Noises/ICE_PRESETS/ICE_ARP_1"  +  ".fxp"
#
# That string matched none of the three passes - pass 1 wants a path without
# its root, pass 2 wants a name ending in "/" + leaf - so it failed on every
# library, and failed worse than silently: the rejection answered "no such
# preset: Vital/Afro/Presets/Banana Wob; did you mean: Vital/Afro/Presets/
# Banana Wob", i.e. it quoted the name it had just refused.
#
# All three extensions are checked because the fault was in the comparison,
# not in one format: a fix that only special-cased .fxp would pass a probe
# aimed at the report and leave .vital and .SerumPreset broken.
last_spelled = None
for lib in ("Serum", "Vital", "Serum 2"):
    one = call(cmd="preset", action="list", library=lib, limit=1)
    files = one.get("files") or []
    if not files:
        # A library this machine does not have cannot be spelled wrongly there.
        print("  SKIP  %s: no presets installed, nothing to spell" % lib)
        continue
    entry = files[0]
    last_spelled = entry
    leaf = entry["path"].split("/")[-1]
    ext = ("." + leaf.rsplit(".", 1)[-1]) if "." in leaf else ""

    plain = call(cmd="preset", action="load", name=entry["name"])
    written = call(cmd="preset", action="load", name=entry["name"] + ext)
    same = (written.get("ok") is not False and not error_of(written)
            and written.get("file") == plain.get("file"))
    check("%s: the display name plus its extension loads the same file" % lib,
          same,
          "name=%r  +%r -> %s" % (entry["name"][:44], ext,
                                  error_of(written)[:90] or written.get("file", "")[-46:]))

# ...and the fix must be stripping a *known* extension, not ignoring the tail
# of the name: a misspelt extension is still a name that does not exist.
if last_spelled:
    typo_ext = call(cmd="preset", action="load", name=last_spelled["name"] + ".fpx")
    check("a misspelt extension is still a name that does not exist",
          typo_ext.get("ok") is False and "no such preset" in error_of(typo_ext),
          "reply=%s" % json.dumps(typo_ext)[:150])

# ---- 7. finding a sound by what it is called -----------------------------
#
# `style` cannot answer most of this library: 62% of it states no style at all,
# so before `q` the only way to reach "that deep bass" was to page through
# thousands of names a hundred at a time.
#
# Nothing below names a particular sound. An earlier draft hard-coded "bass" and
# "pluck" because this machine's library is full of them - which would have made
# every check below fail for the wrong reason on a library of Chinese names or
# numbered patches. The words are taken from the library under test instead, and
# a word that cannot narrow anything (it sits in every name) is skipped rather
# than asserted on.
#
# Each check also asserts on the entries that came back, not on a count alone: a
# build that dropped `q` answers with the whole library, which is exactly the
# case a count-only check cannot see.
whole = call(cmd="preset", action="list")
total_names = whole.get("total") or 0
every = [f["name"] for f in (whole.get("files") or [])]

# The separators the server splits on. A probe that split on spaces only would
# disagree with the thing it is testing on names like "PL_Pads Pluck [BR]".
SEPARATORS = " \t-_/\"'()[]{},;|"


def names_of(reply):
    return [f["name"] for f in (reply.get("files") or [])]


def leaf(name):
    return name.rsplit("/", 1)[-1]


def words_in(name):
    return [w for w in re.split("[" + re.escape(SEPARATORS) + "]+", leaf(name))
            if len(w) >= 3]


counts = {}
for entry in every:
    for w in words_in(entry):
        counts[w] = counts.get(w, 0) + 1

usable = [w for w, n in sorted(counts.items(), key=lambda kv: (-kv[1], kv[0]))
          if 1 < n < total_names]

if not usable:
    print("  SKIP  no word appears in more than one name - nothing here can be "
          "searched for")
else:
    word = usable[0]
    one = call(cmd="preset", action="list", q=word, limit=100)
    hit = [n for n in names_of(one) if word.lower() in n.lower()]
    check("a word taken from this library returns only names holding it",
          bool(one.get("files")) and len(hit) == len(one.get("files"))
              and (one.get("matched") or 0) < total_names,
          "q=%r matched=%s of %s, holding it=%d/%d"
          % (word, one.get("matched"), total_names, len(hit), len(one.get("files"))))

    upper = call(cmd="preset", action="list", q=word.upper(), limit=100)
    check("case does not change what is found",
          one.get("matched") == upper.get("matched") and (one.get("matched") or 0) > 0,
          "q=%r -> %s, upper -> %s" % (word, one.get("matched"), upper.get("matched")))

    # Quoting the phrase, as one does in a search box, must not turn the words
    # into strings that begin with a quote mark. Nothing found it until the
    # separators matched the ones a name is written with.
    quoted = call(cmd="preset", action="list", q='"%s"' % word, limit=100)
    check("quoting the words finds what the bare words find",
          quoted.get("matched") == one.get("matched") and (one.get("matched") or 0) > 0,
          "bare=%s quoted=%s" % (one.get("matched"), quoted.get("matched")))

    # Blank is not a query. It must read as "no filter", not as "nothing matches".
    blank = call(cmd="preset", action="list", q="   ", limit=5)
    check("a blank query filters nothing",
          blank.get("matched") == total_names,
          "matched=%s of %s" % (blank.get("matched"), total_names))

    # The order is part of the answer: with a few hundred names *starting* with
    # the word, a page that interleaved those with the rest would make the caller
    # page for the most obvious match. "Starts the file name" means after the
    # library and folder prefix, which is why the server strips it.
    order_word = None
    for candidate in usable[:40]:
        n_starts = sum(1 for n in every if leaf(n).lower().startswith(candidate.lower()))
        if 0 < n_starts < total_names:
            order_word = candidate
            break

    if order_word:
        page = call(cmd="preset", action="list", q=order_word, limit=100)
        leaves = [leaf(n).lower() for n in names_of(page)]
        first = [i for i, l in enumerate(leaves) if l.startswith(order_word.lower())]
        later = [i for i, l in enumerate(leaves) if not l.startswith(order_word.lower())]
        ordered = (min(later) > max(first)) if (first and later) else bool(first)
        check("names that start with the word are listed before the rest",
              ordered,
              "q=%r page of %d: starts-with=%d, later=%d%s"
              % (order_word, len(leaves), len(first), len(later),
                 "" if later else " (whole page starts)"))
    else:
        print("  SKIP  no word both starts and does not start a file name - the "
              "ordering cannot be told apart from name order here")

    # Two words in either order, using a pair that actually co-occurs.
    pair = None
    for entry in every:
        ws = words_in(entry)
        if len(ws) >= 2:
            pair = (ws[0], ws[1])
            break

    if pair:
        a, b = pair
        forward = call(cmd="preset", action="list", q="%s %s" % (a, b), limit=100)
        backward = call(cmd="preset", action="list", q="%s %s" % (b, a), limit=100)
        both = [n for n in names_of(forward)
                if a.lower() in n.lower() and b.lower() in n.lower()]
        check("two words return only names holding both",
              bool(forward.get("files")) and len(both) == len(forward.get("files")),
              "q=%r matched=%s, holding both=%d/%d"
              % ("%s %s" % (a, b), forward.get("matched"), len(both),
                 len(forward.get("files"))))
        check("and the words may be given in either order",
              (forward.get("matched") or 0) > 0
                  and forward.get("matched") == backward.get("matched")
                  and (forward.get("matched") or 0) < total_names,
              "%s %s=%s   %s %s=%s   of %s"
              % (a, b, forward.get("matched"), b, a, backward.get("matched"),
                 total_names))

    # A query narrows inside the root it was asked for, not across all of them.
    roots = [r for r in (whole.get("roots") or []) if (r.get("count") or 0) >= 20]
    if roots:
        lib = roots[0]["name"]
        lib_all = call(cmd="preset", action="list", library=lib)
        lib_q = call(cmd="preset", action="list", library=lib, q=word, limit=50)
        inside = [n for n in names_of(lib_q) if word.lower() in n.lower()]
        check("a query narrows inside the library that was asked for",
              bool(lib_q.get("files")) and len(inside) == len(lib_q.get("files"))
                  and (lib_q.get("matched") or 0) < (lib_all.get("matched") or 0),
              "%s: %s of %s, holding it=%d/%d"
              % (lib, lib_q.get("matched"), lib_all.get("matched"), len(inside),
                 len(lib_q.get("files"))))

    # Zero hits is where guessing starts, so the answer quotes what it could have
    # been -- but only names that share the word that did match.
    miss = call(cmd="preset", action="list", q="%s zzzznotaword" % word)
    check("a query that matches nothing quotes the nearest names",
          miss.get("matched") == 0 and bool(miss.get("near"))
              and len(miss.get("near") or []) <= 5,
          "matched=%s near=%s" % (miss.get("matched"), (miss.get("near") or [])[:2]))
    check("...and those names do share the word that did match",
          bool(miss.get("near"))
              and all(word.lower() in n.lower() for n in miss["near"]),
          "near=%s" % (miss.get("near") or [])[:2])

    # A filtered reply must not look like a smaller library: `total` is what this
    # caller is allowed to see, and it stays put whatever `q` says.
    check("a query does not shrink the total it reports",
          one.get("total") == total_names and total_names > 0,
          "q reply total=%s, unfiltered total=%s" % (one.get("total"), total_names))

junk = call(cmd="preset", action="list", q="zzzznotapreset")
check("a word nothing shares answers empty, not an error",
      junk.get("matched") == 0 and junk.get("ok") is not False
          and not error_of(junk) and not junk.get("near"),
      "matched=%s near=%s error=%s"
      % (junk.get("matched"), junk.get("near"), error_of(junk)[:60]))

for p in (ed,):
    p.terminate()
    try:
        p.wait(timeout=10)
    except Exception:                             # noqa: BLE001
        p.kill()

try:
    os.remove(card)
except OSError:
    pass
shutil.rmtree(session_dir, ignore_errors=True)
shutil.rmtree(settings_dir, ignore_errors=True)

print()
print("checks=%d fail=%d" % (total[0], len(fails)))
sys.exit(1 if fails else 0)
