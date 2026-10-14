"""Does the reverb width control reach the audio, or only the parameter list?

A control that appears in the parameter list and hands back the number you wrote
proves the bridge works, not that anything is listening to it.  Width is a stereo
property, and the fingerprint's rms averages the channels on purpose - so that a
wide patch does not read as louder than the same patch in mono - which makes it
blind to exactly this kind of change.  sideToMidDb and correlation are not.

The reverb is driven fully wet off a wide chorus, so the field the reverb is
asked to widen is definitely there.  The contour to expect:

    width 0.0    collapsed to mono        correlation ~1.0   sideToMid ~ -120 dB
    width 1.0    the network's own field  correlation < 1    sideToMid higher
    width 2.0    wider than the network   correlation lower  sideToMid higher still

Run it with ErraSynth closed; it starts and stops its own instance.
"""

import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import shoot_ui as S
import errasynth_client as osx
import erra_procs as ep

PARAM = "reverb_stereo_width"

# A wide source for the reverb to work on, then the reverb itself fully wet.
# With no dry path in the mix, width is the only thing that can move the edges.
PATCH = {
    "chorus_on": 1.0,
    "chorus_dry_wet": 1.0,
    "chorus_spread": 1.0,
    "chorus_mod_depth": 0.6,
    "chorus_frequency": 0.0,
    "chorus_feedback": 0.2,
    "reverb_on": 1.0,
    "reverb_dry_wet": 1.0,
    "reverb_size": 0.8,
    "reverb_decay_time": 2.0,
    "reverb_delay": 0.05,
}

WIDTHS = [0.0, 1.0, 2.0]


def kill():
    #  By path, not by name - `taskkill /IM` would also take down the instance
    #  running from D:\errasynth (tools/erra_procs.py explains why).
    ep.kill_instances_of(S.EXE)


def start(timeout=60.0):
    """Start ErraSynth and wait for its control port, not for its window.

    This is an audio measurement, so it does not care whether a window was ever
    drawn, and on a locked or switched-away desktop DWM reports no frame at all
    for a window that is perfectly alive.  The port is the real readiness signal:
    it comes up on first audio.  shoot_ui matches on the pid we launched, so a
    DAW holding an older build cannot be mistaken for the one under test.
    """
    proc, _ = S.launchStandalone(timeout)
    return proc


def main():
    kill()
    time.sleep(1.0)
    proc = start()
    try:
        client = osx.connect(pid=proc.pid)
        client.reset()

        entry = [p for p in client.schema("reverb_stereo_width")]
        if not entry:
            print("FAIL: %s is not in the parameter list" % PARAM)
            return 1
        print("%s -> %s" % (PARAM, entry[0]))
        print()

        client.set_many(PATCH)
        print("%-8s %10s %10s %12s %10s" % ("width", "rmsDb", "sideRmsDb", "sideToMid", "correl"))
        print("-" * 56)
        rows = []
        for width in WIDTHS:
            client.set(PARAM, width)
            read = client.get(PARAM)
            time.sleep(0.2)
            analysis = client.analyze(seconds=2.0, note=48, velocity=0.8)
            rows.append((width, analysis))
            print("%-8.2f %10.2f %10.2f %12.2f %10.3f"
                  % (width, analysis["rmsDb"], analysis["sideRmsDb"],
                     analysis["sideToMidDb"], analysis["correlation"]))
            if abs(read - width) > 1e-4:
                print("   WARNING: wrote %s, read back %s" % (width, read))

        print()
        mono, own, wide = [r[1]["correlation"] for r in rows]
        ok = mono > 0.99 > own > wide
        print("mono collapses (correl %.3f), 1.0 keeps the field (%.3f), "
              "2.0 widens past it (%.3f)" % (mono, own, wide))
        print("VERDICT:", "width reaches the audio" if ok else "NOT proven - see the numbers above")
        return 0 if ok else 1
    finally:
        kill()


if __name__ == "__main__":
    sys.exit(main())
