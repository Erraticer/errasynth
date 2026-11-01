# -*- coding: utf-8 -*-
"""Is `preset list q=` only tuned to *this* machine's library?

    python tools/errasynth_q_probe.py        (PROBE_EXE / LIVE_EXE for another build)

errasynth_name_probe.py searches the real library, which is Serum-shaped: names
like "Serum/Factory/Bass/BA - Deep". A user's library may be Chinese names,
numbered patches, parentheses, quoted phrases - so this one builds a throwaway
library holding exactly those shapes (ERRA_SYNTH_CONTENT_DIR points the synth at
a temp dir, so nothing of the user's own is read, written or renamed) and asks
the same question of each.

What it pinned, when the first version of `q` was checked: every language and
punctuation shape worked except quotes - `q="deep bass"` matched nothing, because
the whole phrase was one token that began with a quotation mark. Quotes, ()[],
comma, semicolon and bar are word separators now. Full stops are not: "v1.2" is
one word in a name, and splitting it would search for "2".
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
import errasynth_client as osx                    # noqa: E402

EXE = os.environ.get("PROBE_EXE") or r"C:\osb\ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"

root = tempfile.mkdtemp(prefix="q_general_")
settings_dir = os.path.join(root, "settings")
content_dir = os.path.join(root, "content")
os.makedirs(settings_dir, exist_ok=True)
os.makedirs(content_dir, exist_ok=True)

NAMES = [
    "深沉的贝斯",
    "预设 001",
    "Deep Bass (Heavy)",
    "Pad - 温和",
    "我的第一个音色",
]

env = dict(os.environ)
env["ERRA_SYNTH_SETTINGS_DIR"] = settings_dir
env["ERRA_SYNTH_CONTENT_DIR"] = content_dir
env["ERRA_AI_SESSION_DIR"] = os.path.join(root, "sessions")

ed = subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, cwd=HERE)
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
if not port:
    ed.terminate()
    print("!! no port")
    sys.exit(1)


def call(**request):
    return osx._talk(port, request, timeout=30.0)


presets = os.path.join(content_dir, "Presets")
os.makedirs(presets, exist_ok=True)
for n in NAMES:
    r = call(cmd="save", path=os.path.join(presets, n + ".errasynth"), overwrite=True)
    if r.get("ok") is False or r.get("saved") is False:
        print("!! save %r -> %s" % (n, r.get("error") or r.get("message")))

listed = call(cmd="preset", action="list", library="ErraSynth")
have = [f["name"] for f in (listed.get("files") or [])]
print("library now holds %d:" % len(have))
for n in have:
    print("   %s" % n)

CASES = [
    # query,        what it must find (a substring of the expected names)
    ("深沉",         "深沉的贝斯"),
    ("贝斯",         "深沉的贝斯"),
    ("我的",         "我的第一个音色"),
    ("first",        None),               # nothing - check zero hits, no crash
    ("deep bass",    "Deep Bass"),
    ("DEEP BASS",    "Deep Bass"),
    ("bass deep",    "Deep Bass"),        # order reversed
    ("(heavy)",      "Deep Bass"),
    ("heavy",        "Deep Bass"),
    ("001",          "预设 001"),
    ("pad 温和",      "Pad - 温和"),
    ("温和 pad",      "Pad - 温和"),
    ("pad-温和",      "Pad - 温和"),
    ('"deep bass"',  "Deep Bass"),        # quoted, as a caller might type it
    ("deep  bass",   "Deep Bass"),        # double space
]

print("\n%-14s %-9s %-5s %s" % ("q", "matched", "ok", "first hit / error"))
fails = 0
for q, expect in CASES:
    r = call(cmd="preset", action="list", q=q, library="ErraSynth")
    names = [f["name"] for f in (r.get("files") or [])]
    got = names[0] if names else ""
    if expect is None:
        ok = (r.get("matched") == 0)
    else:
        ok = any(expect in n for n in names)
    fails += 0 if ok else 1
    print("%-14s %-9s %-5s %s%s"
          % (q, r.get("matched"), "PASS" if ok else "FAIL",
             got[:52] or "(none)",
             ("   want~" + expect) if not ok and expect else ""))

print("\nRESULT: %s (%d/%d)" % ("OK" if fails == 0 else "FAIL", len(CASES) - fails, len(CASES)))

ed.terminate()
try:
    ed.wait(timeout=10)
except Exception:                                 # noqa: BLE001
    ed.kill()
try:
    os.remove(card)
except OSError:
    pass
shutil.rmtree(root, ignore_errors=True)
