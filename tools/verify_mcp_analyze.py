#!/usr/bin/env python3
"""Prove the MCP surface can actually close the loop, not just list tools.

`tools/verify_rack.py` checks that a UI control is wired.  This checks the other
half of an agent's job: that after it writes a parameter it can find out what
happened.  Before `analyze_preset` existed the MCP server could read and write
every parameter but had no way to render, so an agent could only act open-loop -
set a knob, assume it worked, report success.  It is the only tool that sees the
audio, so the question is not "is it in the tool list" but "does it report
something an agent can act on".

What is measured
----------------
  0. signal     - the test stimulus is audible at all, checked before anything
                  else is believed
  1. protocol   - initialize handshake, tools/list, analyze_preset present
  2. errors     - a bad preset path comes back as a normal tool error that names
                  the problem, and the server survives it
  3. parity     - four things, weakest last: the payload echoes the arguments it
                  was asked for, carries the same fields as the command, hangs
                  together internally (the redundant fields still agree with
                  each other, which holds whatever the render did), and returns
                  the same reading the client library does often enough to show
                  the values pass through untouched
  4. scatter    - how far apart repeated renders of one unchanged patch land.
                  This is reported as a number because steps 3 and 5 need it
  5. direction  - a parameter move changes the right reading by clearly more than
                  that scatter: opening the filter raises centroidHz, lowering
                  the oscillator level lowers rmsDb

Three things this file had to learn, all of them the hard way
-------------------------------------------------------------
The default patch is not a steady signal.  Three consecutive renders of it gave
rmsDb -16.82 / -11.19 / -10.92 and three different fingerprints, because it is a
plucky patch whose envelope is still moving across the render window.
`verify_freq_shifter_live.py` documents the same thing for the spectral shape
(five renders, centroids of 401, 706, 610, 401, 401 Hz).  So the stimulus below
is a steady single oscillator with a flat envelope and no effects.

`volume` is not a 0..1 gain.  It reads min 0, max 7399.44, default 5473.04, and
its units are dB.  Writing 1.0 - the obvious "unity" - silences the patch to
about -54 dB, which is how the first version of this file managed to report a
14x brightness ratio that was entirely noise.  The stimulus therefore does not
touch `volume` at all.  The level test uses `osc_1_level`, which really is 0..1.

The render is not bit-reproducible, and neither of the obvious causes is it.
With the modulation matrix verified empty, repeated renders of one frozen
configuration still landed on a small set of readings:

    rmsDb -6.48  centroid 444.1 Hz  zcr 440.0      <- state A
    rmsDb -9.08  centroid 401.5 Hz  zcr 869.3      <- state B

sometimes alternating A B A B, sometimes settling onto one of them after a few
renders, and over a longer run a third and fourth appear (spreads of 6.07 dB and
42.6 Hz over six renders, up to four distinct fingerprints).  Two explanations
were tested and both were wrong: it is not a leftover modulation routing (the
matrix was empty), and it is not voices left sounding by the previous render
(sending an explicit allNotesOff between renders did not remove the second
state - though it did make the tail of the run converge, which is the clue that
the engine is settling rather than behaving randomly).

Comparing readings across the scatter took four attempts, and the three that
failed are worth more than the one that worked:

  * pairwise over consecutive renders - always disagrees, because the engine
    moves state on every render, so the mcp call and the client call sit one
    render apart by construction.  Four pairs were out by an identical
    2.602 dB / 42.56 Hz, which is the signature of a state difference rather
    than a transformed value.
  * state sets from a short run - false alarms; six renders do not saturate a
    space of four states, so a legitimate reading showed up as "one the engine
    never produced".
  * state sets from a long run - still a sampling race; 20 renders gave mcp
    four states and the client three, the extra one just being a rare state the
    client did not happen to draw.

What actually narrows it is an explicit all-notes-off before every render.  With
the modulation matrix verified empty and no voices left sounding, the engine
still moves between renders, but the flush mostly stops it.  Two thirds of the
time a pair still lands on different states and differs by a whole quantum
(3.4 dB / 42.5 Hz); the rest agree to within 0.1 dB and 2 Hz, which is inside
the engine's own within-state jitter rather than a tolerance picked for
convenience.  The measured match rate over four runs was 1 of 6, 4 of 6, 5 of 16
and 7 of 16 - so the flush reduces the flip rate but is not what this file rests
on.

What it rests on is the payload checking itself.  Every reading carries fields
computed from the same render, so `rmsDb == 20*log10(rms)`, `crest == peak/rms`,
`sideRmsDb == 20*log10(sideRms)` and `sideToMidDb == 20*log10(sideRms/midRms)`
hold for whatever the engine produced - which means they hold in every state,
and no amount of settling noise can hide a violation.  A tool that rescaled,
rounded, or converted a unit on the way through breaks at least one of them,
deterministically, on the first payload.  The paired comparison is kept as the
weaker second opinion: it is the only check that compares the tool against the
client library *value by value*, so it is worth seeing, but it is a coin toss
and the threshold is set low accordingly.

Step 5 then asks a different question, and here set comparison is the right
one: not "does the reading match" but "is this reading one the unchanged patch
already produces".  For a measurement that lands on discrete states, that has an
exact answer, and it is the question an agent actually asks.  The scatter itself
is reported and warned about but is not this file's verdict to make: it belongs
to the engine, and the client library shows it just the same.

Usage
-----
    python _with_live.py tools/verify_mcp_analyze.py
    python tools/verify_mcp_analyze.py --port 51234 --preset C:/.../x.SerumPreset
"""

from __future__ import annotations

import argparse
import json
import math
import os
import statistics
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import errasynth_client as osx  # noqa: E402

MCP_SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "errasynth_mcp.py")

# Update alongside the tool table.  A count that nobody has to think about is
# how a whole tool quietly disappears from the surface.
EXPECTED_TOOL_COUNT = 18

FILTER_MODEL_ANALOG = 0.0
FILTER_STYLE_24DB = 1.0
OTHER_EFFECTS = ("distortion", "chorus", "flanger", "phaser", "compressor",
                 "reverb", "delay", "eq", "frequency_shifter", "bode")

# cutoff is carried in semitones (MIDI note numbers; range 8..136).
#   +0  puts the corner on the fundamental: the note survives, its harmonics do
#       not, so the reading should land on the note itself.
#   +60 is wide enough to let a sawtooth through and read as bright.
CUTOFF_DARK = 0.0
CUTOFF_BRIGHT = 60.0

# Below this the render is too quiet for a spectral reading to mean anything.
AUDIBLE_DB = -40.0

# A change has to beat the run-to-run scatter by this much before we call it a
# change.  Three is a judgement call, not a law; what matters is that the bar is
# derived from the measurement rather than picked to make the test pass.  It is
# the secondary criterion - the primary one is set disjointness, below.
SCATTER_MULTIPLE = 3.0

# Scatter bounds.  These guard against a build that makes the render much less
# stable; they are not a quality claim, and the tool is not at fault either way.
SCATTER_WARN_DB = 4.0      # measured: 2.6 to 6.1 dB depending on how it lands
SCATTER_FAIL_DB = 12.0     # at this point the measurement is barely usable

# How close the MCP tool and the client library have to agree for the tool to
# count as a pass-through.  Deliberately far inside the render scatter, so a
# transformed value could not fit - the states sit 3.4 dB and 42.5 Hz apart -
# but loose enough to survive the engine's jitter within one state, measured at
# up to 0.06 dB (9.105 vs 9.160 on the same state across two paths).
PARITY_RMS_DB = 0.1
PARITY_CENTROID_HZ = 2.0

# Renders used to settle the engine before the parity comparison, and pairs
# compared afterwards.  Every render on both sides is preceded by an explicit
# all-notes-off, which mostly stops the engine moving between renders.  Without
# it the reading flips every time and no comparison works at all.
#
# The pair count is set for the likelihood of catching a match rather than for
# precision: four runs of the same code matched on 1 of 6, 4 of 6, 5 of 16 and
# 7 of 16, so 16 pairs is what makes "no match at all" unlikely without
# pretending the number means anything more than that.  Renders are cheap - the
# whole file runs in seconds - and this is the only check here that compares
# values across the two paths, so it is worth over-sampling rather than tuning.
PARITY_SETTLE = 6
PARITY_PAIRS = 16

# A pair has to agree this many times before the values count as passing
# through untouched.  One, deliberately: the internal-consistency check above is
# the deterministic proof, and this is the corroboration.  Requiring a fraction
# of pairs would be requiring a coin to land heads, and the measured rate swung
# between 1 of 6 and 7 of 16 across four runs of identical code.
PARITY_MIN_EXACT = 1

# A disagreement at least this fraction of the render scatter is read as the
# engine having moved state; anything smaller is neither agreement nor a flip,
# and that is the shape a rounding or rescaling bug would take.
FLIP_FRACTION = 0.5

# ------------------------------------------------------------------ JSON-RPC
class McpStdio:
    """The smallest thing that can speak MCP over stdio to our own server."""

    def __init__(self, port: int):
        env = dict(os.environ)
        env["ERRA_SYNTH_PORT"] = str(port)
        env.pop("ERRA_SYNTH_PID", None)       # the port is the more specific answer
        self.proc = subprocess.Popen(
            [sys.executable, MCP_SCRIPT],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
            bufsize=1, env=env,
        )
        self._id = 0

    def _send(self, message: dict) -> None:
        self.proc.stdin.write(json.dumps(message) + "\n")
        self.proc.stdin.flush()

    def request(self, method: str, params: dict | None = None) -> dict:
        self._id += 1
        self._send({"jsonrpc": "2.0", "id": self._id, "method": method, "params": params or {}})
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError("MCP server closed stdout during %s" % method)
        reply = json.loads(line)
        if reply.get("id") != self._id:
            raise RuntimeError("out of step: asked %s, got id %s" % (self._id, reply.get("id")))
        return reply

    def call_tool(self, name: str, arguments: dict | None = None):
        reply = self.request("tools/call", {"name": name, "arguments": arguments or {}})
        result = reply.get("result")
        if result is None:
            raise RuntimeError("tool %s failed at the protocol level: %s" % (name, reply.get("error")))
        text = "".join(part.get("text", "") for part in result.get("content", []))
        return result.get("isError", False), text

    def close(self) -> None:
        try:
            self.proc.stdin.close()
            self.proc.wait(timeout=5)
        except Exception:                      # noqa: BLE001
            self.proc.kill()


def tool_json(mcp: McpStdio, name: str, arguments: dict | None = None) -> dict:
    """Call a tool that is expected to succeed and parse its JSON body."""
    is_error, text = mcp.call_tool(name, arguments)
    if is_error:
        raise RuntimeError("%s returned an error: %s" % (name, text))
    return json.loads(text)


# ------------------------------------------------------------------ stimulus
def stimulus(note: int, cutoff: float, level: float = 1.0) -> dict:
    """A steady, harmonically rich tone so centroidHz has something to say.

    Deliberately silent about `volume`: see the header.  The master gain stays
    wherever the current patch left it, because its range is 0..7399.44 dB and
    the obvious "unity" value would silence everything.
    """
    values = {fx + "_on": 0.0 for fx in OTHER_EFFECTS}
    values.update({
        "bypass": 0.0,
        "osc_1_on": 1.0, "osc_2_on": 0.0, "osc_3_on": 0.0, "sample_on": 0.0,
        "osc_1_phase": 0.0, "osc_1_random_phase": 0.0, "osc_1_wave_frame": 0.0,
        "osc_1_unison_voices": 1.0, "osc_1_spectral_morph_amount": 0.0,
        "osc_1_level": level, "osc_1_pan": 0.0,
        "osc_1_transpose": 0.0, "osc_1_tune": 0.0,
        "filter_1_on": 1.0,
        "filter_1_model": FILTER_MODEL_ANALOG,
        "filter_1_style": FILTER_STYLE_24DB,
        "filter_1_cutoff": float(note) + cutoff,
        "filter_1_resonance": 0.0,
        "filter_1_mix": 1.0,
        "filter_1_blend": 0.0,
        "filter_2_on": 0.0,
        "env_1_delay": 0.0, "env_1_attack": 0.0, "env_1_hold": 0.0,
        "env_1_decay": 0.0, "env_1_sustain": 1.0, "env_1_release": 0.0,
    })
    return values


# ------------------------------------------------------------------ main
def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--pid", type=int, help="instance pid (see tools/errasynth.py instances)")
    parser.add_argument("--port", type=int, help="instance port, if you know it")
    parser.add_argument("--note", type=int, default=57, help="note to render (default 57)")
    parser.add_argument("--seconds", type=float, default=1.5, help="render length (default 1.5)")
    parser.add_argument("--repeats", type=int, default=6,
                        help="settled renders per measurement (default 6; the render scatters, "
                             "so this needs to be more than a handful)")
    parser.add_argument("--preset", help="optional preset path, to exercise analyze_preset(path=...)")
    args = parser.parse_args()

    client = osx.connect(pid=args.pid, port=args.port)
    info = client.hello()
    port = int(info.get("port"))
    print("instance pid %s  port %s  controls %d  version %s"
          % (info.get("pid"), port, info.get("controls"), info.get("version")))

    mcp = McpStdio(port)
    ok = True

    def render(seconds=None):
        return tool_json(mcp, "analyze_preset",
                         {"seconds": seconds or args.seconds, "note": args.note})

    def sample(params: dict, rounds: int) -> list:
        """Apply a configuration, discard the transient, then render `rounds` times."""
        tool_json(mcp, "set_parameters", {"values": params})
        time.sleep(0.05)
        render()
        return [render() for _ in range(rounds)]

    def stats(rows: list) -> dict:
        rms = [float(r["rmsDb"]) for r in rows]
        cen = [float(r["centroidHz"]) for r in rows]
        return {
            "rmsDb": statistics.median(rms),
            "centroidHz": statistics.median(cen),
            "rmsSpread": max(rms) - min(rms),
            "centroidSpread": max(cen) - min(cen),
            "fingerprints": {r["fingerprint"] for r in rows},
            "rows": rows,
        }

    try:
        # ---- 0. is anything actually coming out? ---------------------------
        print("\n[0] the stimulus is audible")
        bright = stats(sample(stimulus(args.note, CUTOFF_BRIGHT), args.repeats))
        print("  steady stimulus (osc 1 only, filter open, master untouched):")
        print("    rmsDb %8.2f   centroid %8.1f Hz   %d distinct fingerprint(s) over %d renders"
              % (bright["rmsDb"], bright["centroidHz"], len(bright["fingerprints"]),
                 args.repeats))
        if bright["rmsDb"] < AUDIBLE_DB:
            print("  FAIL: the stimulus is at %.1f dB, below the %.1f dB floor a spectral"
                  % (bright["rmsDb"], AUDIBLE_DB))
            print("        reading needs.  A measurement this quiet can agree with any")
            print("        expectation by accident, so stop here rather than trust the rest.")
            print("        Usual cause: writing 1.0 to `volume`, whose range is 0..7399.44 dB,")
            print("        or a filter cutoff that closes the signal off entirely.")
            return 2
        print("  above the %.0f dB floor, so the numbers below describe signal" % AUDIBLE_DB)

        # The scatter of this one measurement is the yardstick for everything
        # after it, so it is bound here rather than in step 4 where it is first
        # printed: step 3 already needs it to tell a state flip from a value
        # that was quietly altered on the way through, and step 4 is only the
        # report.  Steps 1 to 3 do not touch `bright`, so the reference stays
        # the measurement taken on the patch this test renders throughout.
        rms_spread = bright["rmsSpread"]
        cen_spread = bright["centroidSpread"]

        # ---- 1. protocol ---------------------------------------------------
        print("\n[1] protocol")
        handshake = mcp.request("initialize", {
            "protocolVersion": "2025-06-18",
            "capabilities": {},
            "clientInfo": {"name": "verify_mcp_analyze", "version": "1.0.0"},
        })["result"]
        listed = mcp.request("tools/list")["result"]["tools"]
        names = [t["name"] for t in listed]
        print("  server %s %s  protocol %s  tools %d"
              % (handshake["serverInfo"]["name"], handshake["serverInfo"]["version"],
                 handshake["protocolVersion"], len(names)))

        if "analyze_preset" not in names:
            print("  FAIL: analyze_preset is not in the tool list - the loop is still broken")
            return 2
        if len(names) != EXPECTED_TOOL_COUNT:
            print("  FAIL: %d tools, expected %d (update EXPECTED_TOOL_COUNT if the "
                  "change was deliberate)" % (len(names), EXPECTED_TOOL_COUNT))
            ok = False
        schema = [t for t in listed if t["name"] == "analyze_preset"][0]["inputSchema"]
        print("  analyze_preset present; accepts %s" % ", ".join(sorted(schema["properties"])))

        # ---- 2. errors -----------------------------------------------------
        print("\n[2] errors are reported, not swallowed")
        is_error, text = mcp.call_tool("analyze_preset", {"path": "C:/no/such/preset.fxp"})
        named = "no such file" in text.lower()
        print("  bogus path -> isError=%s, says %r" % (is_error, text.strip()[:70]))
        if not (is_error and named):
            print("  FAIL: a bad path should come back as an error naming the problem")
            ok = False
        # ...and the server has to still be usable afterwards.
        if tool_json(mcp, "get_preset_name").get("preset") is None:
            print("  FAIL: server did not survive the error")
            ok = False
        else:
            print("  server still answers after the error")

        # ---- 3. parity with the client library ------------------------------
        # Four checks, weakest last.  The header records the three designs that
        # came before this one and why each was wrong; the short version is that
        # a pairwise comparison over consecutive renders can only ever disagree,
        # and any comparison of state sets over a finite run is a sampling race.
        #
        # (a) Deterministic, no audio involved: ask with distinctive arguments
        #     and require the payload to echo them.  A tool that rounded,
        #     rescaled or rebuilt the reading fails here whatever the render does.
        #
        # (b) Same fields as the command, so nothing is dropped or invented.
        #
        # (c) The payload hangs together: the redundant fields still describe
        #     the same render.  Deterministic too, because the identities hold in
        #     every engine state, which makes this the one audio check here that
        #     cannot be decided by the coin toss.
        #
        # (d) The readings themselves, flushed and paired, as corroboration.
        print("\n[3] the tool matches the client library")

        echo = tool_json(mcp, "analyze_preset", {"seconds": 1.25, "note": 61, "velocity": 0.6})
        wrong = []
        if int(echo.get("note", -1)) != 61:
            wrong.append("note came back as %s" % echo.get("note"))
        if abs(float(echo.get("velocity", -1)) - 0.6) > 1e-6:
            wrong.append("velocity came back as %s" % echo.get("velocity"))
        if abs(float(echo.get("requestedSeconds", -1)) - 1.25) > 1e-6:
            wrong.append("requestedSeconds came back as %s" % echo.get("requestedSeconds"))
        if int(echo.get("samples", 0)) <= 0 or float(echo.get("sampleRate", 0)) <= 0.0:
            wrong.append("samples/sampleRate not filled in")
        print("  asked for note 61 / velocity 0.6 / 1.25 s; engine answered note %s, velocity %s,"
              " %s s, %s samples @ %s Hz"
              % (echo.get("note"), echo.get("velocity"), echo.get("requestedSeconds"),
                 echo.get("samples"), echo.get("sampleRate")))
        if wrong:
            print("  FAIL: the tool did not pass its arguments through: %s" % "; ".join(wrong))
            ok = False
        else:
            print("  arguments reach the engine unaltered")

        # (c) The payload has to describe one render.  These identities are
        #     redundant by construction - Source/PluginProcessor.cpp fills in
        #     rms/rmsDb, peak/peakDb/crest, sideRms/sideRmsDb and midRms/sideRms/
        #     sideToMidDb from the same buffer - so they hold for whatever the
        #     render happened to be, in every state the engine lands on.  That
        #     makes this the only audio check in this file whose verdict is not
        #     decided by which state the coin landed on.
        def db(amplitude: float) -> float:
            return 20.0 * math.log10(amplitude) if amplitude > 1.0e-9 else -200.0

        def inconsistencies(row: dict) -> list:
            bad = []

            def close(name, got, want, tol=0.01):
                if abs(float(got) - want) > tol:
                    bad.append("%s is %s, expected %.6g" % (name, got, want))

            rms = float(row["rms"])
            peak = float(row["peak"])
            close("rmsDb", row["rmsDb"], db(rms))
            close("peakDb", row["peakDb"], db(peak))
            close("crest", row["crest"], peak / rms if rms > 1.0e-9 else 0.0)
            if "sideRms" in row:
                mid = float(row["midRms"])
                side = float(row["sideRms"])
                close("sideRmsDb", row["sideRmsDb"], db(side))
                if mid > 1.0e-9 and side > 1.0e-9:
                    close("sideToMidDb", row["sideToMidDb"], 20.0 * math.log10(side / mid))
                elif float(row["sideToMidDb"]) != -120.0:
                    bad.append("sideToMidDb is %s, expected the -120 silence sentinel"
                               % row["sideToMidDb"])
            expected = float(row["requestedSeconds"]) * float(row["sampleRate"])
            if abs(int(row["samples"]) - expected) > 1.0:
                bad.append("samples is %s, expected about %.0f for %s s at %s Hz"
                           % (row["samples"], expected, row["requestedSeconds"],
                              row["sampleRate"]))
            return bad

        print("  rmsDb=20log10(rms), peakDb=20log10(peak), crest=peak/rms,")
        print("  sideToMidDb=20log10(side/mid), samples=requestedSeconds*sampleRate")
        violations = inconsistencies(echo)
        if violations:
            print("  FAIL: the reading does not describe one render: %s"
                  % "; ".join(violations))
            ok = False
        else:
            print("  all identities hold on the argument-echo payload")

        tool_json(mcp, "set_parameters", {"values": stimulus(args.note, CUTOFF_BRIGHT)})
        for _ in range(PARITY_SETTLE):
            tool_json(mcp, "all_notes_off")
            render()
        readings = []
        for _ in range(PARITY_PAIRS):
            tool_json(mcp, "all_notes_off")
            mcp_row = render()
            tool_json(mcp, "all_notes_off")
            client_row = client.analyze(seconds=args.seconds, note=args.note)
            readings.append((mcp_row, client_row))

        print("  flushed (%d settles, then all-notes-off before every render), %d pairs:"
              % (PARITY_SETTLE, PARITY_PAIRS))
        exact = flips = suspicious = 0
        for i, (m_row, c_row) in enumerate(readings):
            d_rms = abs(float(m_row["rmsDb"]) - float(c_row["rmsDb"]))
            d_cen = abs(float(m_row["centroidHz"]) - float(c_row["centroidHz"]))
            if d_rms <= PARITY_RMS_DB and d_cen <= PARITY_CENTROID_HZ:
                verdict = "agree"
                exact += 1
            elif d_rms >= FLIP_FRACTION * rms_spread or d_cen >= FLIP_FRACTION * cen_spread:
                verdict = "state flip (%.3f dB / %.2f Hz)" % (d_rms, d_cen)
                flips += 1
            else:
                verdict = "SUSPICIOUS: %.3f dB / %.2f Hz - neither" % (d_rms, d_cen)
                suspicious += 1
            print("    pair %d  mcp %8.3f dB / %8.2f Hz   client %8.3f dB / %8.2f Hz   %s"
                  % (i + 1, float(m_row["rmsDb"]), float(m_row["centroidHz"]),
                     float(c_row["rmsDb"]), float(c_row["centroidHz"]), verdict))
        print("  %d agreed (to %.1f dB / %.1f Hz), %d were state flips, %d suspicious"
              % (exact, PARITY_RMS_DB, PARITY_CENTROID_HZ, flips, suspicious))
        print("  bar: agreement to %.1f dB / %.1f Hz (the render itself scatters by %.2f / %.1f),"
              % (PARITY_RMS_DB, PARITY_CENTROID_HZ, rms_spread, cen_spread))
        print("  plus no discrepancy too small to be a flip, which is what a rounding bug looks like")
        if exact < PARITY_MIN_EXACT:
            print("  FAIL: only %d pair(s) agreed; the values cannot be shown to pass" % exact)
            print("        through untouched")
            ok = False
        if suspicious:
            print("  FAIL: %d pair(s) differ by an amount that is neither agreement nor a state"
                  % suspicious)
            print("        flip - that is the shape of a value being altered on the way through")
            ok = False

        # ...and the same identities on every payload of the run, not just the
        # echo.  A tool that transformed values in some situations but not
        # others - a clamp, a fallback path, a rounding applied once - would show
        # up here rather than on the arguments.
        broken = []
        for i, (m_row, _c_row) in enumerate(readings):
            found = inconsistencies(m_row)
            if found:
                broken.append("pair %d: %s" % (i + 1, "; ".join(found)))
        print("  %d further payload(s) from this run, %d internally inconsistent"
              % (len(readings), len(broken)))
        if broken:
            print("  FAIL: %s" % broken[0])
            ok = False

        mcp_keys = sorted(readings[0][0].keys())
        client_keys = sorted(readings[0][1].keys())
        missing = [k for k in client_keys if k not in mcp_keys]
        added = [k for k in mcp_keys if k not in client_keys]
        print("  %d fields returned; missing %s, unexpected %s"
              % (len(mcp_keys), missing or "none", added or "none"))
        if missing or added:
            print("  FAIL: the MCP payload does not carry the same fields as the command")
            ok = False
        short = [i + 1 for i, (m, _c) in enumerate(readings)
                 if len(m.get("bandsDb") or []) != 8]
        if short:
            print("  FAIL: bandsDb should carry 8 bands in every payload; wrong in pair(s) %s"
                  % short)
            ok = False
        else:
            print("  bandsDb carries 8 bands in all %d payloads" % len(readings))

        # ---- 4. scatter ----------------------------------------------------
        print("\n[4] how far apart identical renders land")
        cen_frac = cen_spread / bright["centroidHz"] if bright["centroidHz"] > 0 else 0.0
        print("  rmsDb      %s   spread %.3f dB"
              % (" ".join("%.2f" % float(r["rmsDb"]) for r in bright["rows"]), rms_spread))
        print("  centroidHz %s   spread %.1f Hz (%.1f%% of the median)"
              % (" ".join("%.1f" % float(r["centroidHz"]) for r in bright["rows"]),
                 cen_spread, cen_frac * 100.0))
        print("  %d distinct fingerprint(s) over %d renders of one unchanged patch"
              % (len(bright["fingerprints"]), args.repeats))
        print("  the reading lands on a small set rather than scattering freely:")
        print("    rmsDb    %s" % sorted({round(float(r["rmsDb"]), 3) for r in bright["rows"]}))
        print("    centroid %s" % sorted({round(float(r["centroidHz"]), 1) for r in bright["rows"]}))
        print("  step 5 tests a change against that set, which is exact, and against")
        print("  %.0fx the spread, which says how much confidence the margin buys" % SCATTER_MULTIPLE)
        print("  it is the engine settling, not the tool: the client library shows it too")
        if rms_spread > SCATTER_FAIL_DB:
            print("  FAIL: %.2f dB of scatter is past even the %.0f dB sanity bound, so the"
                  % (rms_spread, SCATTER_FAIL_DB))
            print("        level readings are too unstable to conclude anything from")
            ok = False
        elif rms_spread > SCATTER_WARN_DB:
            print("  WARN: %.2f dB of scatter, above the %.0f dB this usually lands within"
                  % (rms_spread, SCATTER_WARN_DB))
            print("        - expected, not a failure, but it makes the level test thin")

        # ---- 5. direction ---------------------------------------------------
        print("\n[5] a change must land outside what the unchanged patch produces")
        # Two criteria, both principled.  Set disjointness is exact and is the
        # question an agent actually asks: "is this reading one I already get
        # without changing anything?"  The multiple of the spread says how much
        # confidence the margin buys.
        unchanged_rms = {round(float(r["rmsDb"]), 3) for r in bright["rows"]}
        unchanged_cen = {round(float(r["centroidHz"]), 1) for r in bright["rows"]}

        def gap(value, states):
            return min(abs(value - s) for s in states)

        dark = stats(sample(stimulus(args.note, CUTOFF_DARK), args.repeats))
        quiet = stats(sample(stimulus(args.note, CUTOFF_BRIGHT, level=0.25), args.repeats))

        cen_change = bright["centroidHz"] - dark["centroidHz"]
        cen_gap = gap(round(dark["centroidHz"], 1), unchanged_cen)
        print("  filter on the note   (cutoff note%+g) centroid %8.1f Hz  rmsDb %6.2f"
              % (CUTOFF_DARK, dark["centroidHz"], dark["rmsDb"]))
        print("  filter wide open     (cutoff note%+g) centroid %8.1f Hz  rmsDb %6.2f"
              % (CUTOFF_BRIGHT, bright["centroidHz"], bright["rmsDb"]))
        print("  centroid moved %+.1f Hz; %.1f Hz clear of the unchanged set; %.2fx the spread"
              % (cen_change, cen_gap, cen_change / cen_spread if cen_spread else float("inf")))
        if dark["rmsDb"] < AUDIBLE_DB:
            print("  FAIL: the dark reading is at %.1f dB, so the difference above may be noise"
                  % dark["rmsDb"])
            ok = False
        if cen_gap <= 0.0:
            print("  FAIL: the dark reading is inside the set an unchanged patch produces,")
            print("        so opening the filter cannot be distinguished from the scatter")
            ok = False
        if cen_change <= SCATTER_MULTIPLE * max(cen_spread, dark["centroidSpread"]):
            print("  FAIL: the centroid move does not clear %.0fx the render-to-render spread"
                  % SCATTER_MULTIPLE)
            ok = False
        # A 24 dB/oct filter parked on the fundamental should leave the reading
        # at the note itself - a semantic check, not just "smaller".
        if abs(dark["centroidHz"] - 220.0) > 60.0:
            print("  note: the dark reading is %.1f Hz, not near the 220 Hz it is filtered"
                  % dark["centroidHz"])
            print("        down to; the oscillator in this patch may not be a plain tone")

        rms_change = bright["rmsDb"] - quiet["rmsDb"]
        rms_gap = gap(round(quiet["rmsDb"], 3), unchanged_rms)
        rms_bar = SCATTER_MULTIPLE * max(rms_spread, quiet["rmsSpread"])
        print("  osc_1_level 1.00     -> rmsDb %6.2f" % bright["rmsDb"])
        print("  osc_1_level 0.25     -> rmsDb %6.2f" % quiet["rmsDb"])
        print("  level dropped %.2f dB; %.2f dB clear of the unchanged set; bar %.2f dB"
              % (rms_change, rms_gap, rms_bar))
        if rms_gap <= 0.0:
            print("  FAIL: the quiet reading is inside the set an unchanged patch produces")
            ok = False
        if rms_change <= rms_bar:
            print("  FAIL: quartering the oscillator level did not clear %.0fx the spread"
                  % SCATTER_MULTIPLE)
            ok = False
        elif rms_change < 2.0 * rms_bar:
            print("  WARN: the level margin is %.2fx the bar - a real change, but this axis"
                  % (rms_change / rms_bar if rms_bar else float("inf")))
            print("        is the weaker of the two because rmsDb scatters in dB")
        if not bright["fingerprints"].isdisjoint(dark["fingerprints"]):
            print("  FAIL: the fingerprint did not change between the two cutoff settings")
            ok = False

        # ---- optional: the import-and-measure path --------------------------
        if args.preset:
            print("\n[6] analyze_preset(path=...) imports first, then measures")
            if not os.path.isfile(args.preset):
                print("  FAIL: no such preset: %s" % args.preset)
                ok = False
            else:
                r = tool_json(mcp, "analyze_preset",
                              {"path": args.preset, "seconds": args.seconds, "note": args.note})
                imported = r.get("imported")
                print("  imported=%s  preset=%s  rmsDb=%.2f  centroid=%.1f Hz"
                      % (imported, r.get("preset"), float(r["rmsDb"]), float(r["centroidHz"])))
                if imported is not True:
                    print("  FAIL: the import did not report success")
                    ok = False
                if r.get("preset") in (None, ""):
                    print("  FAIL: no preset name came back, so nothing was measured")
                    ok = False
        else:
            print("\n[6] import-and-measure path skipped (pass --preset to exercise it)")

        mcp.call_tool("all_notes_off")
    finally:
        mcp.close()

    print("\nRESULT: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
