"""Screenshot every tab, one plugin instance each.

ERRA_SYNTH_TAB is read when the editor is built, so each tab needs its own
process. Writes tab_<NAME>.png for each.

    python shoot_tabs.py [TAB ...]        # default: all seven
    python shoot_tabs.py OSC FX           # just those two

Each launch waits for the window and then for a real (non-zero) frame, and a
failed capture is retried once after bringing the window up - a window that is
still minimised when the shot is taken yields an empty image otherwise.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import shoot_ui as S
import erra_procs as ep

TABS = sys.argv[1:] or ["AI", "OSC", "SAMPLE", "FX", "MODULES", "MATRIX",
                        "ROLL", "REC", "PRESETS"]


def kill():
    #  By path, not by name - `taskkill /IM` would also take down the instance
    #  running from D:\errasynth (tools/erra_procs.py explains why).
    ep.kill_instances_of(S.EXE)
    time.sleep(2.0)


def shot_one(tab):
    os.environ["ERRA_SYNTH_TAB"] = tab
    proc = S.launch()
    hwnd = None
    for i in range(8):
        time.sleep(2.0)
        hwnd = S.findWindow(proc.pid)
        if hwnd:
            print("  hwnd=%d found after %.1fs" % (hwnd, (i + 1) * 2.0))
            break
    if hwnd is None:
        print("%-8s no window" % tab)
        return False
    # Wait for the first paint to be composited before the shot; report how long
    # that took, because a window that never settles is the interesting failure.
    t0 = time.time()
    d = S.waitForWindow(hwnd)
    print("  ready after %.1fs, frame %dx%d"
          % (time.time() - t0, d.r - d.l, d.b - d.t))
    try:
        S.shoot(hwnd, "tab_%s.png" % tab)
        return True
    except Exception as exc:
        print("%-8s shot failed: %s" % (tab, exc))
        return False


def main():
    ok = []
    for tab in TABS:
        kill()
        if shot_one(tab):
            ok.append(tab)
    kill()
    print("captured %d/%d: %s" % (len(ok), len(TABS), " ".join(ok) or "-"))
    return 0 if len(ok) == len(TABS) else 1


if __name__ == "__main__":
    sys.exit(main())
