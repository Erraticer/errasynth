"""Does a control that names a frequency also state the frequency?

    python tools/ai_units_probe.py              (LIVE_EXE=<path> for another build)

`filter_1_cutoff` is measured in semitones because the engine's cutoff is a note
number, not a frequency. The number is right and unusable: a caller who wants
900 Hz has to know that note 69 is 440 Hz, and nothing in the reply says so.

A real model hit exactly that. Asked to set the cutoff to 900 Hz, it read
`min 8, max 136, units semitones`, was not sure the reference was the MIDI one,
loaded the `controls` skill to look it up, did not find it there either, and
converted by convention in the end - four rounds for a question the reply could
have answered in the first one.

So `describe` (and therefore `list` and `get`) and `set` now report `hz` beside
the semitones, for the controls whose name is a place on the frequency axis
(cutoffs and centres) and not for the ones whose semitones are a distance
(transposes, bend ranges, mod depths). This drives a live instance through its
own control port and checks both halves - plus the replies that must not change
shape because of it.

Nothing here goes near the AI page: the reply is what the model reads, so the
reply is what is tested.
"""
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import errasynth_client as osx

RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CANDIDATES = [os.path.join(t, RELEASE) for t in (r"C:\osb", r"D:\osb-ws_preset")]
EXE = os.environ.get("LIVE_EXE") or next(
    (c for c in CANDIDATES if os.path.exists(c)), CANDIDATES[0])
PORT = int(os.environ.get("PROBE_PORT", "9779"))

fails = []
total = [0]


def check(label, ok, detail):
    total[0] += 1
    print(("  PASS  " if ok else "  FAIL  ") + label + "   " + detail)
    if not ok:
        fails.append(label)


def hz_of(semitones):
    """The conversion the engine uses, written here as the oracle.

    Independent of the C++ on purpose: 69 is A440 and each semitone is a factor
    of 2^(1/12), which is the whole claim under test.
    """
    return 440.0 * 2.0 ** ((semitones - 69.0) / 12.0)


def entry(client, name):
    for p in client.schema(name):
        if p.get("name") == name:
            return p
    return {}


def launch():
    env = dict(os.environ)
    env["ERRA_SYNTH_PORT"] = str(PORT)
    p = subprocess.Popen([EXE], env=env, cwd=HERE,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    deadline = time.time() + 60
    while time.time() < deadline:
        if p.poll() is not None:
            raise SystemExit("the standalone exited during startup (rc=%s)" % p.returncode)
        try:
            return p, osx.connect(pid=p.pid)
        except Exception:
            time.sleep(0.5)
    p.kill()
    raise SystemExit("no control port appeared for pid %d" % p.pid)


def main():
    print("exe:", EXE)
    proc, client = launch()
    try:
        # ---- the cutoff: a place on the frequency axis ---------------------
        client.call(cmd="reset", name="filter_1_cutoff")
        e = entry(client, "filter_1_cutoff")
        check("the cutoff is still measured in semitones",
              str(e.get("units", "")).strip() == "semitones",
              "units=%r min=%s max=%s" % (e.get("units"), e.get("min"), e.get("max")))

        # 60 is middle C. If the reference were note 0 - the mistake that turns
        # 900 Hz into 450 Hz - this number would be 16.35.
        near_c = hz_of(e.get("value", 0.0))
        check("60 semitones reads as middle C, and the reply says so",
              "hz" in e and abs(e["hz"] - near_c) < 0.2,
              "value=%s hz=%s expected=%.1f" % (e.get("value"), e.get("hz"), near_c))

        client.raw({"cmd": "set", "name": "filter_1_cutoff", "value": 81.39})
        e = entry(client, "filter_1_cutoff")
        check("900 Hz written as semitones comes back as 900 Hz",
              abs(e.get("hz", 0.0) - 900.0) < 0.3,
              "value=%s hz=%s" % (e.get("value"), e.get("hz")))
        check("and the semitones it came from are still there",
              abs(e.get("value", 0.0) - 81.39) < 0.01,
              "value=%s" % e.get("value"))

        # ---- a distance in the same unit has no frequency ------------------
        e = entry(client, "filter_1_blend_transpose")
        check("a transpose in semitones has no hz",
              str(e.get("units", "")).strip() == "semitones" and "hz" not in e,
              "units=%r hz=%s" % (e.get("units"), e.get("hz")))
        e = entry(client, "pitch_bend_range")
        check("nor does a bend range", "hz" not in e,
              "units=%r hz=%s" % (e.get("units"), e.get("hz")))
        e = entry(client, "phaser_mod_depth")
        check("nor a mod depth", "hz" not in e,
              "units=%r hz=%s" % (e.get("units"), e.get("hz")))

        # ---- the rest of the family, so the rule is a rule -----------------
        e = entry(client, "reverb_pre_high_cutoff")
        check("the reverb shelves are frequencies too",
              "hz" in e and e["hz"] > 0,
              "value=%s hz=%s" % (e.get("value"), e.get("hz")))
        e = entry(client, "phaser_center")
        check("and so are the centres",
              "hz" in e and e["hz"] > 0,
              "value=%s hz=%s" % (e.get("value"), e.get("hz")))

        # ---- what a write says back ---------------------------------------
        # This is the reply that ends the round trip: a caller that wrote 900 Hz
        # can check it without a follow-up read.
        reply = client.raw({"cmd": "set", "name": "filter_1_cutoff", "value": 81.39})
        check("a write confirms in Hz as well as in semitones",
              abs(reply.get("hz", 0.0) - 900.0) < 0.3,
              "reply=%s" % {k: reply.get(k) for k in ("name", "value", "hz")})
        reply = client.raw({"cmd": "set", "name": "filter_1_drive", "value": 6.0})
        check("a write that is not a frequency is unchanged",
              "hz" not in reply,
              "reply=%s" % {k: reply.get(k) for k in ("name", "value", "hz")})

        # The batch is how a whole idea is written - oscillator, filter and
        # envelope in one call - so it is the form that most often carries a
        # cutoff. Leaving the frequency out of it would put the conversion back
        # in the caller's hands exactly where the prompt sends it.
        batch = client.raw({"cmd": "setMany",
                            "values": {"filter_1_cutoff": 81.39, "filter_1_drive": 3.0}})
        batch_hz = (batch.get("hz") or {})
        check("a batch write reports the frequency per control",
              abs(batch_hz.get("filter_1_cutoff", 0.0) - 900.0) < 0.3
              and "filter_1_drive" not in batch_hz,
              "hz=%s applied=%s" % (batch_hz, batch.get("applied")))

        # ---- the shapes that must not have changed ------------------------
        single = client.call(cmd="get", name="filter_1_cutoff")
        check("get reports it on the single form", "hz" in single,
              "hz=%s" % single.get("hz"))
        many = client.get_many(["filter_1_cutoff", "filter_1_drive"])
        check("and the batch form is still a map of numbers",
              all(isinstance(v, (int, float)) for v in many.values()),
              str(many))

        # ---- the ends of the range ----------------------------------------
        # 8..136 is 13 Hz to 21 kHz. Under 1 kHz the reply keeps one decimal,
        # above it rounds: the digits a raw conversion carries are noise that
        # invites copying, and neither readout shows them.
        client.raw({"cmd": "set", "name": "filter_1_cutoff", "value": 8})
        low = entry(client, "filter_1_cutoff").get("hz", 0.0)
        check("the bottom of the range reads 13 Hz",
              abs(low - 12.98) < 0.15, "hz=%s expected=13.0" % low)
        client.raw({"cmd": "set", "name": "filter_1_cutoff", "value": 136})
        high = entry(client, "filter_1_cutoff").get("hz", 0.0)
        check("the top reads 21 kHz, rounded to whole Hz",
              abs(high - round(hz_of(136.0))) < 1.5,
              "hz=%s expected=%d" % (high, round(hz_of(136.0))))

        client.reset(name="filter_1_cutoff")
    finally:
        client.close()
        subprocess.run(["taskkill", "/F", "/PID", str(proc.pid)],
                       capture_output=True)

    print()
    print("checks=%d pass=%d fail=%d" % (total[0], total[0] - len(fails), len(fails)))
    if fails:
        print("failed:")
        for f in fails:
            print("  - " + f)
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
