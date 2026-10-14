"""Does the FX rack strip actually follow the engine?

The strip is only useful if it and the FX page read the same parameters, so
this drives the engine over the control port (as an external host would), then
photographs the strip. Expectation: every LED whose parameter was set to 1
comes up in its module accent, the dry/wet bars move, and the readouts show the
values that were written.

    python verify_rack.py [out.png]

Requires Pillow. Shoots the Standalone build, so nothing else may be using it.
"""
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import shoot_ui as S
import errasynth_client as osx
import erra_procs as ep

# (effect, on-param, mix-param, value to write, and whether to switch it on).
# The set covers on and off, a 0, a 100, and three mid values, so a widget that
# is stuck on one value cannot pass.
PLAN = [
    ("dist",   "distortion_on", "distortion_mix", 0.35, True),
    ("chorus", "chorus_on",     "chorus_dry_wet", 1.00, True),
    ("flange", "flanger_on",    "flanger_dry_wet", 0.00, False),
    ("phaser", "phaser_on",     "phaser_dry_wet", 0.72, True),
    ("comp",   "compressor_on", "compressor_mix", 0.50, True),
    ("eq",     "eq_on",         None,             0.00, True),
    ("delay",  "delay_on",      "delay_dry_wet",  1.00, True),
    ("reverb", "reverb_on",     "reverb_dry_wet", 0.25, True),
    ("filter", "filter_fx_on",  "filter_fx_mix",  0.60, True),
]


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "tab_rack_driven.png"

    #  By path, not by name - `taskkill /IM` would also take down the instance
    #  running from D:\errasynth (tools/erra_procs.py explains why).
    ep.kill_instances_of(S.EXE)
    time.sleep(2)

    os.environ["ERRA_SYNTH_TAB"] = "FX"
    proc = S.launch()

    hwnd = None
    for _ in range(8):
        time.sleep(2.0)
        hwnd = S.findWindow(proc.pid)
        if hwnd:
            break
    if hwnd is None:
        print("no window")
        return 1
    time.sleep(2.0)

    try:
        with osx.connect() as synth:
            for _, on, mix, value, wantOn in PLAN:
                synth.set(on, 1.0 if wantOn else 0.0)
                if mix is not None:
                    synth.set(mix, value)

            # Read them back: a write that did not stick would make the photo a
            # lie, and a photo of a widget that never received the write proves
            # nothing at all.
            print("%-22s %-8s %-8s" % ("parameter", "wrote", "engine"))
            bad = 0
            for _, on, mix, value, wantOn in PLAN:
                for name, want in ((on, 1.0 if wantOn else 0.0),
                                   (mix, value) if mix is not None else (None, None)):
                    if name is None:
                        continue
                    got = synth.get(name)
                    flag = "" if abs(got - want) < 1e-3 else "  <-- MISMATCH"
                    bad += bool(flag)
                    print("%-22s %-8.3f %-8.3f%s" % (name, want, got, flag))
            print("readback mismatches: %d" % bad)

        # The editor polls at 20Hz, so give it a beat to notice.
        time.sleep(1.5)
        S.shoot(hwnd, out)
    finally:
        subprocess.run(["taskkill", "/F", "/PID", str(proc.pid)], capture_output=True)

    print("wrote %s" % out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
