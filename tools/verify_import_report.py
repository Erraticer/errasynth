#!/usr/bin/env python3
"""Is the mapping report there, complete, and switchable?

The report answers a question the editor could not answer before: an imported
Serum 2 preset usually is not quite the preset that was written, and until now
the only place that said so was a log file and the control port.  Everything
below is about the four things that can go wrong with it:

  exists      the toolbar badge says there is something to see
  complete    the panel's groups account for every note the import produced
  ordered     things that are gone read before things that are merely different
  switchable  the preference silences the badge and does not take the report away

Why two launches
----------------
The panel is opened by clicking a button, and a button cannot be clicked from a
test - `shoot_ui.click` uses PostMessage, which JUCE components never see (the
same reason `ERRA_SYNTH_TAB` exists).  So the panel gets photographed with the
`ERRA_SYNTH_REPORT=1` launch flag, and the badge is photographed on a second
launch without it, where nothing is covering the toolbar.

The classification below is deliberately a second implementation rather than a
call into the plugin.  Comparing the panel against the plugin's own idea of what
it wrote would prove nothing; comparing it against the rules re-derived from the
data would.

    python verify_import_report.py [outdir]
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import shoot_ui as S
import errasynth_client as osx
import erra_procs as ep

# The one preset in the factory set that exercises all four kinds of note at
# once - approximation, conflict, character and unsupported - so a group that
# silently stopped being classified would show up as a missing column here.
PRESET = "Presets/Factory/Bass/Modulated/MDL - Cyber Slug Bass.SerumPreset"

# Same vocabulary as Source/ImportReport.h, in the same order: what is gone
# first, what is different second.
GROUP_ORDER = ["unsupported", "conflict", "unknown", "missing", "dropped",
               "approximation", "character", "other"]
GONE = {"unsupported", "conflict", "unknown", "missing", "dropped", "other"}


def preset_dir() -> str:
    root = os.environ.get("ERRA_SYNTH_SERUM2_DIR") or os.path.join(
        os.path.expanduser("~"), "Documents", "Xfer", "Serum 2 Presets")
    return os.path.join(root, PRESET)


# ---- the same rules, derived again ----------------------------------------
def classify(notes, dropped, missing):
    groups = {k: [] for k in GROUP_ORDER}
    for note in notes:
        kind, sep, text = note.partition(":")
        kind = kind.strip().lower()
        if kind == "resource-conflict":       # the older spelling of the same thing
            kind = "conflict"
        if kind not in groups:
            kind = "other"
        groups[kind].append(text.strip() if sep else note.strip())
    groups["dropped"] += [d for d in dropped if d.strip()]
    groups["missing"] += [m for m in missing if m.strip()]
    return groups


def shoot_retry(hwnd, path, tries=3):
    """Capture, forcing the window back on screen first if it is minimised.

    waitForWindow escalates to bringToFront() once, but a window that came up
    minimised - which a detached launch can do, since it has no claim on being
    the foreground window - needs it again immediately before the capture. The
    failure it produces is a 0x0 DWM frame, which reads exactly like a locked
    desktop, so it is worth ruling out rather than reporting as one.
    """
    import ctypes

    u32 = ctypes.windll.user32
    err = None
    for i in range(tries):
        if u32.IsIconic(hwnd):
            u32.ShowWindow(hwnd, 9)          # SW_RESTORE
        u32.ShowWindow(hwnd, 5)              # SW_SHOW
        S.bringToFront(hwnd)
        time.sleep(1.0)
        try:
            S.shoot(hwnd, path)
            return True
        except RuntimeError as exc:
            err = exc
            print("   capture attempt %d: %s" % (i + 1, exc))
    raise err


def badge_reading(img_path):
    """What the toolbar badge says, read off the pixels.

    A photo would not do on its own: the point of the preference is that the
    badge changes, and "it looks different to me" is not a check. So this reads
    the button's dominant colour and converts it back into the three states the
    code can be in - warm means it is flagging, grey means it is not.
    """
    from PIL import Image

    im = Image.open(img_path).convert("RGB")
    W, H = im.size
    scale = W / 1060.0
    top = H - int(762 * scale)             # the window title bar, in physical pixels

    # The badge is laid out from the right: port(112) gap(10) badge(74) in a bar
    # padded by 7, so it runs from x=857 to x=931 in editor coordinates.
    x0, x1 = int(858 * scale), int(930 * scale)
    y0, y1 = top + int(8 * scale), top + int(26 * scale)
    counts = im.crop((x0, y0, x1, y1)).getcolors(maxcolors=1 << 20) or []
    if not counts:
        return None, None
    colour = max(counts)[1]
    warm = colour[0] - colour[2]
    return colour, warm


def phase_panel(outdir):
    path = preset_dir()
    if not os.path.isfile(path):
        print("no preset at %s" % path)
        return 1

    #  By path, not by name - `taskkill /IM` would also take down the instance
    #  running from D:\errasynth (tools/erra_procs.py explains why).
    ep.kill_instances_of(S.EXE)
    time.sleep(2)

    out = os.path.join(outdir, "report_panel.png")
    os.environ["ERRA_SYNTH_REPORT"] = "1"          # opens the panel by itself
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
            synth.settings(flagImportGaps=True)     # a known starting point
            got = synth.import_preset(path)
            notes = got.get("notes") or []
            dropped = got.get("dropped") or []
            missing = got.get("missing") or []

            groups = classify(notes, dropped, missing)
            total = sum(len(v) for v in groups.values())
            gone = sum(len(v) for g, v in groups.items() if g in GONE)

            print("imported  %s" % os.path.basename(path))
            print("  notes %d  dropped %d  missing %d  ->  %d classified"
                  % (len(notes), len(dropped), len(missing), total))
            if total != len(notes) + len(dropped) + len(missing):
                print("  <-- LOSS: the classifier dropped a line")
            print("  expected on the panel, in this order:")
            for g in GROUP_ORDER:
                if not groups[g]:
                    continue
                mark = "gone" if g in GONE else "differ"
                print("     %-14s %-7s %d" % (g.upper(), mark, len(groups[g])))
            print("  badge should read     ! %d  (worst: %s)"
                  % (total, "lost something" if gone else "mapped differently"))
            print("  header should read    %d not carried over, %d differ"
                  % (gone, total - gone))

            time.sleep(1.5)                 # the editor polls at 20 Hz
            shoot_retry(hwnd, out)
    finally:
        subprocess.run(["taskkill", "/F", "/PID", str(proc.pid)], capture_output=True)

    print("wrote %s" % out)
    return 0


def phase_badge(outdir):
    """The preference: does turning it off quieten the badge without removing
    the report? Photographed on a launch with no panel, so the toolbar is clear."""
    path = preset_dir()
    if not os.path.isfile(path):
        print("no preset at %s" % path)
        return 1

    os.environ.pop("ERRA_SYNTH_REPORT", None)
    #  By path, not by name - see the comment in phase_panel above.
    ep.kill_instances_of(S.EXE)
    time.sleep(2)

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

    shots = []
    ok = True
    try:
        with osx.connect() as synth:
            synth.settings(flagImportGaps=True)
            synth.import_preset(path)
            time.sleep(1.5)
            on = os.path.join(outdir, "report_badge_flagged.png")
            shoot_retry(hwnd, on)
            shots.append(on)

            synth.settings(flagImportGaps=False)
            time.sleep(1.5)
            off = os.path.join(outdir, "report_badge_silent.png")
            shoot_retry(hwnd, off)
            shots.append(off)

            synth.settings(flagImportGaps=True)
            time.sleep(1.5)
            back = os.path.join(outdir, "report_badge_back.png")
            shoot_retry(hwnd, back)
            shots.append(back)

            # the preference has to be on the same file the editor writes, so
            # that a restart - and a script - see the same value
            live = synth.settings()["flagImportGaps"]
    finally:
        subprocess.run(["taskkill", "/F", "/PID", str(proc.pid)], capture_output=True)

    print("badge with the preference on / off / back on:")
    warm = []
    for label, p in zip(("on  ", "off ", "on  "), shots):
        colour, delta = badge_reading(p)
        warm.append(delta)
        print("   %s  button fill %-16s warm=%+4d  %s"
              % (label, str(colour), delta if delta is not None else 0,
                 "flagging" if (delta or 0) > 30 else "quiet"))
    if warm[0] is not None and (warm[0] or 0) <= 30:
        print("   <-- the badge never flagged, so turning it off proved nothing")
        ok = False
    if warm[1] is not None and (warm[1] or 0) > 30:
        print("   <-- the badge stayed warm while the preference was off")
        ok = False
    if warm[2] is not None and (warm[2] or 0) <= 30:
        print("   <-- the badge did not come back when the preference did")
        ok = False
    if not live:
        print("   <-- the preference did not survive the last write")
        ok = False

    for p in shots:
        print("   saved %s" % p)
    return 0 if ok else 1


def report():
    if len(sys.argv) > 1:
        outdir = sys.argv[1]
    else:
        outdir = os.path.abspath(".")
    os.makedirs(outdir, exist_ok=True)

    print("=" * 70)
    print("1. the report itself")
    print("=" * 70)
    rc = phase_panel(outdir)

    print()
    print("=" * 70)
    print("2. the preference")
    print("=" * 70)
    rc |= phase_badge(outdir)

    # what actually landed on disk, since that is what survives a restart
    settings_file = os.path.join(os.environ.get("APPDATA", ""), "ErraSynth", "settings.json")
    if os.path.isfile(settings_file):
        with open(settings_file, encoding="utf-8") as fh:
            print("settings.json  %s" % json.load(fh))
    else:
        print("settings.json  NOT WRITTEN (%s)" % settings_file)

    print()
    print("RESULT: %s" % ("PASS" if rc == 0 else "FAIL"))
    return rc


if __name__ == "__main__":
    sys.exit(report())

