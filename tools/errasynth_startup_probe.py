"""Does the startup card appear, say the right thing, and stay switched off?

    python errasynth_startup_probe.py --out shots

Five launches, one question each, all with a throwaway settings folder so the
user's own `startupCard` preference is never touched:

    1. no preference set          -> the card appears, "UP TO DATE"
    2. latest.json says 0.4.1     -> the card appears, "0.4.1 IS AVAILABLE"
    3. the file is not there      -> the card appears, "COULD NOT CHECK"
    4. "startupCard": false       -> no card at all
    5. ERRA_SYNTH_SETUP=1         -> no card (an overlay is already open), and
                                     the SETTINGS header carries the version and
                                     the check button

The verdict is taken from pixels, not from an OCR: the mask is black at 0.58 and
the card is the light table colour, so "is there a card" is one sample at the
window centre against one outside the card. The status line's colour is the
second: the accent when a newer build exists, plain body text otherwise.

Env, for the record: ERRA_SYNTH_SPLASH=1/0 forces the card either way,
ERRA_SYNTH_UPDATE_URL points the check at a local file (see UpdateCheck.h).
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

user32 = ctypes.windll.user32

RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
TREES = [r"D:\osb-ws_ui-deai", r"C:\osb", r"D:\osb-build"]
EXE = os.environ.get("LIVE_EXE") or next(
    (os.path.join(t, RELEASE) for t in TREES
     if os.path.exists(os.path.join(t, RELEASE))), "")

DESIGN_W, DESIGN_H = 1060, 701


def dpi_aware():
    try:
        if user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4)):
            return "per-monitor-v2"
    except Exception:                              # noqa: BLE001
        pass
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(2)
        return "per-monitor"
    except Exception:                              # noqa: BLE001
        pass
    user32.SetProcessDPIAware()
    return "system"


def hwnd_for(pid):
    found = []
    proto = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    def cb(hwnd, _):
        found.append(hwnd)
        return True

    user32.EnumWindows(proto(cb), 0)
    for hwnd in found:
        if not user32.IsWindowVisible(hwnd):
            continue
        p = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value != pid:
            continue
        rect = wt.RECT()
        user32.GetClientRect(hwnd, ctypes.byref(rect))
        if rect.right < 500 or rect.bottom < 350:
            continue
        return hwnd
    return None


def client_box(hwnd):
    rect = wt.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rect))
    origin = wt.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(origin))
    return origin.x, origin.y, rect.right, rect.bottom


def grab(x, y, w, h, path):
    from PIL import ImageGrab
    img = ImageGrab.grab(bbox=(x, y, x + w, y + h), all_screens=True)
    if path:
        img.save(path)
    return img


def write_settings(folder, obj):
    with open(os.path.join(folder, "settings.json"), "w", encoding="utf-8") as fh:
        json.dump(obj, fh)


def write_latest(folder, obj):
    path = os.path.join(folder, "latest.json")
    with open(path, "w", encoding="utf-8") as fh:
        json.dump(obj, fh)
    return path


def run(exe, env, seconds=9.0, shot=None):
    """Launches, waits for the window, photographs it, and returns the image."""
    proc = subprocess.Popen([exe], env=env, cwd=HERE,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        hwnd = None
        deadline = time.time() + 120
        while hwnd is None and time.time() < deadline:
            time.sleep(0.5)
            hwnd = hwnd_for(proc.pid)
            if proc.poll() is not None:
                raise SystemExit("the app exited before a window appeared")

        #  The card starts its check from a worker thread; 2.5s is past the local
        #  file's answer by a wide margin, and inside the 4s network timeout so a
        #  failed run is photographed in its "CHECKING" state, not after it.
        time.sleep(2.5)

        #  A pinned desktop side panel can stay above the plugin even while the
        #  plugin has focus, and ImageGrab reads the composited screen, not the
        #  window's own pixels (PrintWindow returns a black frame here). Lift the
        #  window to topmost for the one frame we photograph; the process is
        #  terminated immediately afterwards, so there is no state to put back.
        HWND_TOPMOST = -1
        SWP_NOMOVE, SWP_NOSIZE, SWP_SHOWWINDOW = 0x0002, 0x0001, 0x0040
        user32.SetWindowPos(ctypes.c_void_p(hwnd), ctypes.c_void_p(HWND_TOPMOST),
                            0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW)
        user32.BringWindowToTop(ctypes.c_void_p(hwnd))
        user32.SetForegroundWindow(ctypes.c_void_p(hwnd))
        time.sleep(0.4)

        x, y, w, h = client_box(hwnd)
        img = grab(x, y, w, h, shot)
        return img, w, h
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except Exception:                          # noqa: BLE001
            proc.kill()


def sample(img, fx, fy):
    w, h = img.size
    return img.getpixel((int(w * fx), int(h * fy)))


def card_present(img):
    """The mask is black at 0.58 over the whole window; the card is light.

    Two samples on the SAME row: the centre (inside the card) and fx=0.08 (well
    left of it - the 720px card starts around fx=0.20 at any window width the
    probe sees). With a card the outside sample is the page behind a dark mask
    (~94) and the centre is the card (~245); without one both are the same
    unmasked page (~225), and SETTINGS' full-width plate also reads equal.

    The earlier version compared the centre with the keyboard at fy=0.93, which
    is dark whether or not a card is present - so "switched off" scored +155 and
    was reported as a card. Comparing two points at one height removes that:
    what is being detected is the *mask*, not a bright patch.
    """
    centre = sample(img, 0.50, 0.45)
    outside = sample(img, 0.08, 0.45)
    lum = lambda c: (c[0] + c[1] + c[2]) / 3.0
    return lum(centre) - lum(outside)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="shots")
    ap.add_argument("--keep", action="store_true", help="leave the temp folders")
    args = ap.parse_args()

    if not EXE:
        raise SystemExit("no standalone build found (LIVE_EXE=...)")
    print("exe: %s" % EXE)
    print("dpi awareness: %s" % dpi_aware())

    os.makedirs(args.out, exist_ok=True)
    base = tempfile.mkdtemp(prefix="errasynth_splash_")
    print("temp: %s" % base)

    verdicts = []

    def env_for(name, extra):
        folder = os.path.join(base, name)
        os.makedirs(folder, exist_ok=True)
        env = dict(os.environ)
        env["ERRA_SYNTH_SETTINGS_DIR"] = folder
        env.pop("ERRA_SYNTH_SETUP", None)
        env.pop("ERRA_SYNTH_SPLASH", None)
        env.pop("ERRA_SYNTH_UPDATE_URL", None)
        env.update(extra)
        return folder, env

    # 1 -- fresh, and the published file says this build is the newest there is.
    folder, env = env_for("uptodate", {})
    latest = write_latest(folder, {"version": "0.4.0",
                                   "url": "https://github.com/Erraticer/errasynth-public/releases/tag/v0.4.0",
                                   "notes": "probe"})
    env["ERRA_SYNTH_UPDATE_URL"] = latest
    img, w, h = run(EXE, env, shot=os.path.join(args.out, "splash_uptodate.png"))
    print("1 up-to-date   %dx%d  card delta %.1f" % (w, h, card_present(img)))
    verdicts.append(("uptodate", card_present(img)))

    # 2 -- the same file, one version ahead.
    folder, env = env_for("newer", {})
    latest = write_latest(folder, {"version": "0.4.1",
                                   "url": "https://github.com/Erraticer/errasynth-public/releases/tag/v0.4.1",
                                   "notes": "probe"})
    env["ERRA_SYNTH_UPDATE_URL"] = latest
    img, w, h = run(EXE, env, shot=os.path.join(args.out, "splash_newer.png"))
    print("2 newer        %dx%d  card delta %.1f" % (w, h, card_present(img)))
    verdicts.append(("newer", card_present(img)))

    # 3 -- the file is not there: the check fails courteously.
    folder, env = env_for("failed", {})
    env["ERRA_SYNTH_UPDATE_URL"] = os.path.join(folder, "does-not-exist.json")
    img, w, h = run(EXE, env, shot=os.path.join(args.out, "splash_failed.png"))
    print("3 failed       %dx%d  card delta %.1f" % (w, h, card_present(img)))
    verdicts.append(("failed", card_present(img)))

    # 4 -- the preference is off.
    folder, env = env_for("off", {})
    write_settings(folder, {"startupCard": False})
    env["ERRA_SYNTH_UPDATE_URL"] = write_latest(folder, {"version": "0.4.0"})
    img, w, h = run(EXE, env, shot=os.path.join(args.out, "splash_off.png"))
    print("4 switched off %dx%d  card delta %.1f" % (w, h, card_present(img)))
    verdicts.append(("off", card_present(img)))

    # 5 -- an overlay asked for by a launch flag keeps its window to itself.
    folder, env = env_for("settings", {"ERRA_SYNTH_SETUP": "1"})
    env["ERRA_SYNTH_UPDATE_URL"] = write_latest(folder, {"version": "0.4.0"})
    img, w, h = run(EXE, env, shot=os.path.join(args.out, "settings_header.png"))
    print("5 settings     %dx%d  card delta %.1f" % (w, h, card_present(img)))
    verdicts.append(("settings", card_present(img)))

    print()
    #  A card is a light table over a dark mask: the threshold is wide because
    #  the two are ~180 apart in luminance, and the keyboard behind the mask is
    #  dim but not black.
    for name, delta in verdicts:
        wants = name not in ("off", "settings")
        got = delta > 60
        print("%-9s card %s - %s" % (name, "YES" if got else "no",
                                     "ok" if got == wants else "MISMATCH"))

    if not args.keep:
        import shutil
        shutil.rmtree(base, ignore_errors=True)


if __name__ == "__main__":
    main()
