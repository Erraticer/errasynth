"""Are samples kept with the user's content instead of in AppData?

The sample browser used to fall back to %APPDATA%\\ErraSynth\\Samples.  Samples
are something the user made, and the README tells them Documents\\ErraSynth is
the folder to back up - so a backup silently lost every sample.  The fallback is
now the content tree, and the folder is created with the rest of that tree.

This proves the second half: move the folder away, start the plugin, and check
it comes back.  It creates an empty folder, so it is safe to run repeatedly, and
it restores whatever it found.

    python verify_samples_dir.py

Expectation: "recreated by the plugin: True" with the control port up (a plugin
that failed to load would leave the folder missing).

Requires the control-port client in this folder.  Shoots the Standalone build,
so nothing else may be using it.
"""
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

EXE = r"C:\osb\ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CONTENT = os.path.join(
    os.path.expanduser("~"), "Documents", "ErraSynth")
SAMPLES = os.path.join(CONTENT, "Samples")
PARKED = os.path.join(CONTENT, "Samples.probe-bak")

import errasynth_client as osx  # noqa: E402
import erra_procs as ep  # noqa: E402


def kill():
    #  By path, not by name - `taskkill /IM` would also take down the instance
    #  running from D:\errasynth (tools/erra_procs.py explains why).
    ep.kill_instances_of(EXE)
    time.sleep(1.0)


def main():
    kill()

    if not os.path.isdir(SAMPLES):
        print("SKIP: %s does not exist yet - run the plugin once first" % SAMPLES)
        return 2
    if os.path.isdir(PARKED):
        shutil.rmtree(PARKED)

    os.rename(SAMPLES, PARKED)
    print("parked      :", SAMPLES, "->", os.path.basename(PARKED))
    print("still there?:", os.path.isdir(SAMPLES))

    port_up = False
    problems = []
    try:
        proc = subprocess.Popen([EXE], stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL)
        client = None
        for _ in range(60):
            try:
                client = osx.connect(pid=proc.pid)
                break
            except Exception:
                time.sleep(0.5)
        port_up = client is not None
        if client is not None:
            client.close()
        time.sleep(1.0)

        recreated = os.path.isdir(SAMPLES)
        print("plugin loaded (control port up):", port_up)
        print("recreated by the plugin        :", recreated)

        if not port_up:
            problems.append("the plugin never came up, so this run proves nothing")
        if not recreated:
            problems.append("%s was not recreated with the content tree" % SAMPLES)
    finally:
        kill()
        if not os.path.isdir(SAMPLES):
            os.makedirs(SAMPLES)
        for name in os.listdir(PARKED):
            dst = os.path.join(SAMPLES, name)
            if not os.path.exists(dst):
                shutil.copy2(os.path.join(PARKED, name), dst)
        shutil.rmtree(PARKED)
        print("restored    :", os.listdir(SAMPLES))

    print()
    if problems:
        for p in problems:
            print("FAIL:", p)
        return 1
    print("PASS: Samples is created by the plugin, inside the content tree")
    return 0


if __name__ == "__main__":
    sys.exit(main())
