"""Does reading a preset answer with what changed, and does saving keep a reason?

    python tools/preset_read_probe.py       (LIVE_EXE=<path> to point at another build)

The preset pack needs two doors to work, and until this round neither held:

  - Reading. `library preset_read` answered with the whole `settings` object -
    850 scalars, 176 KB to 830 KB on disk - which the page then cut at 16000
    characters. clipToolResult shortens arrays, `settings` is an object, so the
    cut fell through to a byte slice and the reply was not even valid JSON. The
    author's note sat behind the dump and was always the first thing lost.

  - Writing. `save` took a path and nothing else. The engine has carried
    setAuthor / setComments / setStyle since it was Vital and no caller in the
    fork ever set them, so everything the AI saved came out mute - and a preset
    with no note cannot be borrowed from later, which is the whole point.

So the checks run in that order: the read returns a difference and the note
survives it; the write takes a note, a style and an author and the file reads
back with them; and the two refusals (.fxp, a style nobody can filter by) name
what to do instead rather than accepting the value and dropping it.

Each check prints PASS/FAIL and the last line is RESULT. Nothing here needs a
model, and nothing touches the user's own library: the content root is a temp
directory, so every preset this probe reads or writes is a copy.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import errasynth_client as osx                    # noqa: E402  (path set above)

RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CANDIDATES = [os.path.join(t, RELEASE) for t in (r"C:\osb", r"D:\osb-ws_preset-pack")]
EXE = os.environ.get("LIVE_EXE") or os.environ.get("PROBE_EXE") or next(
    (c for c in CANDIDATES if os.path.exists(c)), CANDIDATES[0])

SOURCE_PRESETS = os.path.join(
    os.path.expanduser("~"), "Documents", "ErraSynth", "Presets")

# A throwaway store for preferences, sessions and the whole content tree. The
# content root is what makes this probe safe: `save` here writes a preset, and
# a preset written into the user's library would be a real file with the probe's
# name on it.
store = tempfile.mkdtemp(prefix="errasynth_preset_probe_")
content_dir = os.path.join(store, "content")
presets_dir = os.path.join(content_dir, "Presets")
os.makedirs(presets_dir)
settings_dir = os.path.join(store, "settings")
session_dir = os.path.join(store, "sessions")
os.makedirs(settings_dir)
os.makedirs(session_dir)

# One preset with a live matrix and named wavetables, and one that is close to
# stock. Both are copies; the originals are read-only for this probe.
SUBJECTS = ["Dubstep - Sheet Metal Growl.errasynth", "Default.errasynth"]
for name in SUBJECTS:
    src = os.path.join(SOURCE_PRESETS, name)
    if os.path.exists(src):
        shutil.copy2(src, os.path.join(presets_dir, name))
    else:
        print("!! missing source preset, cannot run: %s" % src)
        shutil.rmtree(store, ignore_errors=True)
        sys.exit(1)

env = dict(os.environ)
env["ERRA_SYNTH_SETTINGS_DIR"] = settings_dir
env["ERRA_AI_SESSION_DIR"] = session_dir
env["ERRA_SYNTH_CONTENT_DIR"] = content_dir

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
    shutil.rmtree(store, ignore_errors=True)
    sys.exit(1)

print("control port %d" % port)


def call(**request):
    return osx._talk(port, request, timeout=20.0)


fails = []
total = [0]


def check(label, ok, detail=""):
    total[0] += 1
    print(("  PASS  " if ok else "  FAIL  ") + label + ("   " + detail if detail else ""))
    if not ok:
        fails.append(label)


def read_preset(name, **extra):
    # The errasynth library's root is the content directory, not its Presets
    # subfolder, so a preset is named "Presets/<file>" - which is also the form
    # the listing hands out.
    request = dict(cmd="library", action="preset_read", library="errasynth",
                   path="Presets/" + name)
    request.update(extra)
    return call(**request)


# ---- 1. the read is a difference, and it fits ------------------------------
read = read_preset(SUBJECTS[0])
nondefault = read.get("nondefault")
check("preset_read answers with `nondefault`, not the whole document",
      isinstance(nondefault, dict) and "settings" not in read,
      "keys=%s" % sorted(read.keys())[:8])
check("it is a difference and not a dump",
      isinstance(nondefault, dict) and 0 < len(nondefault) < 200,
      "%s of the scalars left their default" % len(nondefault or {}))
check("`defaulted` says how many did not",
      isinstance(read.get("defaulted"), int) and read.get("defaulted", 0) > 100,
      "defaulted=%s" % read.get("defaulted"))
check("the whole reply fits well inside the 16000-character cut",
      len(json.dumps(read)) < 4000,
      "%d chars" % len(json.dumps(read)))

# ---- 2. the parts that used to be structurally empty ----------------------
mods = read.get("modulations")
check("`modulations` is read from inside settings, so it is not empty",
      isinstance(mods, list) and len(mods) > 0,
      "%d live slot(s)" % (len(mods) if isinstance(mods, list) else -1))
first = mods[0] if isinstance(mods, list) and mods else {}
check("each slot carries the two fields that give its numbers a meaning",
      first.get("source") and first.get("destination") and isinstance(first.get("slot"), int),
      json.dumps(first)[:120])
check("and the slot number is the 1-based one mod_curve takes, not the index",
      isinstance(first.get("slot"), int) and first.get("slot") > 0
      and "index" not in first,
      "slot=%s" % first.get("slot"))
check("`wavetables` is read from inside settings too",
      isinstance(read.get("wavetables"), list),
      "%d named table(s)" % len(read.get("wavetables") or []))

# ---- 3. full:1 still answers the old question -----------------------------
full = read_preset(SUBJECTS[0], full=True)
settings = full.get("settings")
check("full:1 returns the settings document when it is asked for",
      isinstance(settings, dict) and len(settings) > 100 and full.get("full") is True,
      "%d keys" % (len(settings) if isinstance(settings, dict) else -1))

# ---- 4. save keeps a reason ----------------------------------------------
NOTE = ("Low end that stays put under a kick. The weight is env_2's decay, "
        "not osc_1_level; the grunt is drive on the filter, not a second osc. "
        "For a variant, shorten env_2 and raise filter_1_resonance.")
saved = call(cmd="save",
             path=os.path.join(presets_dir, "Probe - Reason.errasynth"),
             note=NOTE, style="Bass", author="Probe")
check("save accepts a note, a style and an author",
      saved.get("saved") is True,
      "message=%s" % str(saved.get("message"))[:80])
check("and echoes them, so the caller can see what landed",
      saved.get("note") == NOTE and saved.get("style") == "Bass"
      and saved.get("author") == "Probe",
      "style=%r author=%r" % (saved.get("style"), saved.get("author")))

back = read_preset("Probe - Reason.errasynth")
check("the note comes back byte for byte through preset_read",
      back.get("notes") == NOTE,
      "%d chars read back" % len(back.get("notes") or ""))
check("the style is stated in the file, not inferred from the path",
      back.get("style") == "Bass" and back.get("styleFrom") == "file",
      "style=%r styleFrom=%r" % (back.get("style"), back.get("styleFrom")))

# ---- 5. the two refusals name a way out -----------------------------------
bad = call(cmd="save",
           path=os.path.join(presets_dir, "Probe - Bad.errasynth"),
           style="Bassline")
message = str(bad.get("error", ""))
check("a style the browser cannot filter by is refused with the nine names",
      "Bassline" in message and "Percussion" in message and "Sequence" in message,
      message[:110])

fxp = call(cmd="save",
           path=os.path.join(presets_dir, "Probe - Note.fxp"), note=NOTE)
message = str(fxp.get("error", ""))
check("a .fxp is refused for a note rather than truncating it silently",
      "62" in message and ".errasynth" in message,
      message[:110])
check("and the refusals left no file behind",
      not os.path.exists(os.path.join(presets_dir, "Probe - Bad.errasynth"))
      and not os.path.exists(os.path.join(presets_dir, "Probe - Note.fxp")))

print()
print("checks=%d fail=%d" % (total[0], len(fails)))
if fails:
    for f in fails:
        print("  FAILED: " + f)

ed.terminate()
try:
    ed.wait(timeout=15)
except Exception:                                 # noqa: BLE001
    ed.kill()
shutil.rmtree(store, ignore_errors=True)
print("RESULT: %s" % ("FAILED" if fails else "PASS"))
sys.exit(1 if fails else 0)
