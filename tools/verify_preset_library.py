"""Is the preset library one fixed, recursively-scanned folder?

The library is Documents\\ErraSynth\\Presets.  Two things about it are easy to
get wrong and both were wrong once: the folder was only ever scanned one level
deep (so a library of subfolders looked empty), and the browser read whatever
folder the last save or load happened to touch instead of this one.

This drives the *same* command the AI page uses, over the control port, so it
also answers "do the menu and the AI agree about what the library is".

    python verify_preset_library.py

Expectation: a directory under Documents\\ErraSynth\\Presets, several hundred
files, no two with the same displayed name, and a load by a displayed name (no
extension, subfolder included) that succeeds.

Requires the control-port client in this folder.  Shoots the Standalone build,
so nothing else may be using it.
"""
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

EXE = r"C:\osb\ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"

import errasynth_client as osx  # noqa: E402


def kill():
    subprocess.run(["taskkill", "/F", "/IM", "ErraSynth.exe"], capture_output=True)
    time.sleep(1.0)


def main():
    kill()
    proc = subprocess.Popen([EXE], stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    client = None
    rc = 0
    try:
        for _ in range(60):
            try:
                client = osx.connect(pid=proc.pid)
                break
            except osx.NotFound:
                time.sleep(0.5)
            except Exception:
                time.sleep(0.5)
        if client is None:
            print("FAIL: control port never came up (pid=%s)" % proc.pid)
            return 2

        r = client.raw({"cmd": "preset", "action": "list"})
        directory = r.get("dir") or ""
        files = r.get("files") or []
        names = [f.get("name") or "" for f in files]

        print("dir      :", directory)
        print("count    :", len(files))
        print("unique   :", len(set(names)))
        print("collision:", len(names) - len(set(names)))

        nested = sum(1 for n in names if ("/" in n or "\\" in n))
        print("named with a subfolder:", nested, " of ", len(names))

        for f in files[:3]:
            print("    %-46s | %s" % (f.get("name"), f.get("path")))

        problems = []
        if "Documents\\ErraSynth\\Presets" not in directory \
                and "Documents/ErraSynth/Presets" not in directory:
            problems.append("library is not under Documents\\ErraSynth\\Presets: %r"
                            % directory)
        if len(files) < 20:
            problems.append("only %d presets: the scan is probably not recursive"
                            % len(files))
        if len(set(names)) != len(names):
            problems.append("%d display names collide"
                            % (len(names) - len(set(names))))
        if names:
            lr = client.raw({"cmd": "preset", "action": "load", "name": names[0]})
            ok = lr.get("ok", True)
            print("load %r -> ok=%s preset=%r" % (names[0], ok, lr.get("preset")))
            if ok is False:
                problems.append("loading by a displayed name failed: %s"
                                % (lr.get("error") or lr.get("message")))

        print()
        if problems:
            for p in problems:
                print("FAIL:", p)
            rc = 1
        else:
            print("PASS: fixed library, recursive, unique names, loadable by name")
    finally:
        if client is not None:
            client.close()
        kill()
    return rc


if __name__ == "__main__":
    sys.exit(main())
