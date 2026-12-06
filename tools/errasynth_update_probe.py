"""Photograph the four faces of SETTINGS' CHECK FOR UPDATES button.

    python errasynth_update_probe.py --out shots_update

Why there is no mouse in here: a synthetic cursor cannot drive a JUCE Button -
it must believe the pointer is still over the control at *release*, and posted
WM_LBUTTONDOWN/UP sequences are dropped about a third of the time. The app
therefore exposes ERRA_SYNTH_UPDATE_PROBE=1, which presses the same button
lambda once, deferred, as soon as SETTINGS is laid out. What this probe tests is
the part that can be tested from pixels: the face the button paints for each
answer, and the 6-second revert.

Four launches, one answer each, all pointing ERRA_SYNTH_UPDATE_URL at a local
file so nothing reaches the network:

    1. 0.4.0            -> UP TO DATE
    2. 0.4.1            -> GET 0.4.1   (the button becomes the link)
    3. missing file     -> CHECK FAILED, then back to CHECK FOR UPDATES
    4. slow local file  -> CHECKING... while the answer is in flight

The verdict is a pixel sample of the button's text row, not an OCR: `accent`
asks whether the row is more purple than grey (GET x.y), `red` whether it is
more red (CHECK FAILED). The printed numbers are the samples; look at the PNGs
for the words.
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import errasynth_startup_probe as base  # noqa: E402  (shared window/grab code)

user32 = base.user32


def launch(exe, env):
    return subprocess.Popen([exe], env=env, cwd=HERE,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def topmost(hwnd):
    SWP_NOMOVE, SWP_NOSIZE, SWP_SHOWWINDOW = 0x0002, 0x0001, 0x0040
    base.user32.SetWindowPos(base.ctypes.c_void_p(hwnd), base.ctypes.c_void_p(-1),
                             0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW)
    base.user32.BringWindowToTop(base.ctypes.c_void_p(hwnd))
    base.user32.SetForegroundWindow(base.ctypes.c_void_p(hwnd))


def wait_window(proc):
    deadline = time.time() + 60
    while time.time() < deadline:
        hwnd = base.hwnd_for(proc.pid)
        if hwnd is not None:
            return hwnd
        if proc.poll() is not None:
            raise SystemExit("the app exited before a window appeared")
        time.sleep(0.25)
    raise SystemExit("no window appeared")


def shot(hwnd, path):
    topmost(hwnd)
    time.sleep(0.25)
    x, y, w, h = base.client_box(hwnd)
    return base.grab(x, y, w, h, path)


def button_samples(img):
    """The most saturated text pixel inside the CHECK FOR UPDATES button.

    The button is at header right - 72 - 8 - 150 .. right - 72 - 8 in design
    pixels (see SettingsOverlay::resized). A single sample at its centre lands
    on the face, not on the word - the face is the same pale plate in four
    states. The *text* is what changes, so scan the box and keep the pixel with
    the widest channel spread: measured on the four faces here, that is
    grey (116,123,138) for CHECKING/UP TO DATE, red (207,87,89) for CHECK
    FAILED and purple (143,111,216) for GET x.y. The verdict is the colour of
    that one pixel; the PNGs are for reading the words.
    """
    w, h = img.size
    k = w / 1060.0
    x0, x1 = int((1060 - 72 - 8 - 150) * k), int((1060 - 72 - 8) * k)
    y0, y1 = int(72 * k), int(100 * k)
    x0, x1 = max(0, x0), min(w - 1, x1)
    y0, y1 = max(0, y0), min(h - 1, y1)
    best = None
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            c = img.getpixel((x, y))
            spread = max(c) - min(c)
            if best is None or spread > best[0]:
                best = (spread, c, (x, y))
    return best[1], best[2]


def face_of(px):
    """Which of the four faces does that most-saturated pixel belong to?"""
    r, g, b = px
    if r - g > 60 and r - b > 60:
        return "red (CHECK FAILED)"
    if b - g > 50 and b - r > 40:
        return "purple (GET x.y)"
    if max(px) < 190:
        return "grey (CHECKING or UP TO DATE)"
    return "?"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="shots_update")
    ap.add_argument("--live-exe", default=os.environ.get("LIVE_EXE") or base.EXE)
    args = ap.parse_args()

    if not args.live_exe or not os.path.exists(args.live_exe):
        raise SystemExit("no standalone build found (--live-exe or LIVE_EXE=...)")
    print("exe: %s" % args.live_exe)
    print("dpi awareness: %s" % base.dpi_aware())
    os.makedirs(args.out, exist_ok=True)
    root = tempfile.mkdtemp(prefix="errasynth_update_")

    def env_for(name):
        folder = os.path.join(root, name)
        os.makedirs(folder, exist_ok=True)
        env = dict(os.environ)
        env["ERRA_SYNTH_SETTINGS_DIR"] = folder
        env["ERRA_SYNTH_SETUP"] = "1"           # land on SETTINGS
        env["ERRA_SYNTH_UPDATE_PROBE"] = "1"    # and press CHECK once
        env["ERRA_SYNTH_SPLASH"] = "0"
        env.pop("ERRA_SYNTH_UPDATE_URL", None)
        return folder, env

    def scenario(name, payload, delay, label):
        folder, env = env_for(name)
        if payload is None:
            env["ERRA_SYNTH_UPDATE_URL"] = os.path.join(folder, "missing.json")
        elif isinstance(payload, dict):
            env["ERRA_SYNTH_UPDATE_URL"] = base.write_latest(folder, payload)
        else:                              # a slow HTTP answer
            env["ERRA_SYNTH_UPDATE_URL"] = payload
        proc = launch(args.live_exe, env)
        try:
            hwnd = wait_window(proc)
            time.sleep(delay)
            path = os.path.join(args.out, "settings_%s.png" % name)
            img = shot(hwnd, path)
            px, at = button_samples(img)
            print("%-9s %-22s text %-28s -> %s" %
                  (name, label, "%s %s" % (px, face_of(px)), path))
            return img
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=15)
            except Exception:              # noqa: BLE001
                proc.kill()

    # 1 -- answered: this is the newest build.
    scenario("uptodate", {"version": "0.4.0"}, 1.2, "UP TO DATE")

    # 2 -- answered: one newer. With ERRA_SYNTH_UPDATE_URL pointing at our local
    # file, the button's `url` comes from the payload, but we never click it.
    scenario("newer", {"version": "0.4.1",
                       "url": "https://example.invalid/release"}, 1.2, "GET 0.4.1")

    # 3 -- no file at all: the failure face, then the 6-second revert. Same
    # launch, two photographs - a fresh process would start from the default
    # face and prove nothing about the revert.
    folder, env = env_for("failed")
    env["ERRA_SYNTH_UPDATE_URL"] = os.path.join(folder, "missing.json")
    proc = launch(args.live_exe, env)
    try:
        hwnd = wait_window(proc)
        time.sleep(1.2)
        p1 = os.path.join(args.out, "settings_failed.png")
        img = shot(hwnd, p1)
        px1, _ = button_samples(img)
        print("%-9s %-22s text %s %s -> %s" %
              ("failed", "CHECK FAILED", px1, face_of(px1), p1))
        time.sleep(6.0)                       # the revert is at 6000ms
        p2 = os.path.join(args.out, "settings_failed_reverted.png")
        img2 = shot(hwnd, p2)
        px2, _ = button_samples(img2)
        print("%-9s %-22s text %s %s -> %s" %
              ("reverted", "CHECK FOR UPDATES", px2, face_of(px2), p2))
        if face_of(px2) != face_of(px1):
            print("  revert: OK (face changed back)")
        else:
            print("  revert: CHECK - compare the two PNGs")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except Exception:                     # noqa: BLE001
            proc.kill()

    # 4 -- a local HTTP server that answers after 2s, so the 150ms probe lands
    # in the CHECKING face. There is no network: it is 127.0.0.1.
    import http.server
    import threading

    body = json.dumps({"version": "0.4.0"}).encode()

    class Slow(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            time.sleep(2.0)
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *a):
            pass

    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Slow)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    url = "http://127.0.0.1:%d/latest.json" % srv.server_address[1]
    try:
        scenario("checking", url, 0.9, "CHECKING...")
    finally:
        srv.shutdown()

    print("\nLook at the four PNGs for the words; the pixels above only separate")
    print("accent (purple) from plain (grey/red). No mouse was used.")


if __name__ == "__main__":
    main()
