"""Confirm the wavetable view follows the engine.

    python wave_check.py PATH_TO_FXP OUT_PREFIX

Launches the standalone build on the OSC tab, screenshots it, imports a Serum
preset through the control interface, then screenshots again. The engine's
default wavetable has a single frame; a Serum 1 preset that carries wavetable
data should turn the caption into "FRAME n / N" and change the waveform, which
is what proves the view is reading live engine state rather than a default.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import shoot_ui as S

sys.path.insert(0, r"C:\Users\weixi\WorkBuddy\2026-09-23-20-46-20\serum-synth\opensynth\tools")
import opensynth_client as osx


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 1

    fxp, prefix = sys.argv[1], sys.argv[2]

    proc = S.launch()
    hwnd = None
    for _ in range(6):
        time.sleep(3)
        hwnd = S.findWindow(proc.pid)
        if hwnd:
            break
    if hwnd is None:
        print("no window appeared")
        return 1

    if S.u32.IsIconic(hwnd):
        S.u32.ShowWindow(hwnd, 4)
        time.sleep(1.0)

    client = osx.connect(pid=proc.pid)
    print("preset before import:", client.preset())
    S.shoot(hwnd, "%s_before.png" % prefix)

    result = client.import_preset(fxp)
    print("import ->", result)
    time.sleep(2.5)
    print("preset after import :", client.preset())
    S.shoot(hwnd, "%s_after.png" % prefix)

    # The on-screen keyboard reads the same key-state array a MIDI note ends up
    # in, so holding a note here exercises the highlight path that an external
    # keyboard would drive.
    client.note_on(60, 0.9)
    time.sleep(0.4)
    S.shoot(hwnd, "%s_note.png" % prefix)
    client.note_off(60)
    print("  note screenshot taken and note released")

    with open("_ui_pid.txt", "w") as fh:
        fh.write("%d %d" % (proc.pid, hwnd))
    print("pid=%d hwnd=%d" % (proc.pid, hwnd))
    return 0


if __name__ == "__main__":
    sys.exit(main())
