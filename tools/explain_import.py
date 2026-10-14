"""Import presets and print everything the converter said about each one.

The library-wide reports answer "how bad is this in aggregate". This answers the
question you have while fixing one thing: what exactly did the converter do with
*this* preset, in order.  Notes are the substitutions and drops, `dropped` is a
parameter Vital has no home for (always a bug), and `missing` is an external file
that did not resolve.

    python tools/explain_import.py "Factory/Arp/ARP - Aardvark.SerumPreset"
    python tools/explain_import.py path/to/Some.fxp --kind serum1
    python tools/explain_import.py "Factory/..." --grep Bode
    python tools/explain_import.py "Factory/..." "Factory/..." --grep Bode

Pass several presets to reuse one launch; a fresh standalone takes seconds to
come up, so the batch is much faster than looping the command.

A path relative to a preset library is resolved against the Serum 2 library, then
the Serum 1 one, so library-relative paths are enough.  By default the tool
starts its own standalone build and stops it afterwards.  `--attach` reuses a
live instance instead - only do that when you know which build it is, because a
DAW with an older plugin loaded answers on the same port and reports itself as
ErraSynth just the same.
"""

import argparse
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import shoot_ui as S
import errasynth_client as osx
import erra_procs as ep

DOCS = os.path.join(os.path.expanduser("~"), "Documents", "Xfer")
LIBRARIES = [
    (os.environ.get("ERRA_SYNTH_SERUM2_DIR") or os.path.join(DOCS, "Serum 2 Presets"),
     ".SerumPreset"),
    (os.environ.get("ERRA_SYNTH_SERUM_DIR") or os.path.join(DOCS, "Serum Presets"),
     ".fxp"),
]


def kill():
    #  By path, not by name. `taskkill /IM ErraSynth.exe` matches on the image
    #  name, and two binaries on this machine carry it - the one this file
    #  launches and the one the user is listening to at D:\errasynth. A by-name
    #  sweep takes both down (tools/erra_procs.py has the whole story).
    ep.kill_instances_of(S.EXE)


def library_roots():
    """Where a library-relative preset path is looked for.

    The reports and the converter name presets relative to the *preset* folder
    ("Factory/Arp/ARP - Aardvark.SerumPreset"), but Serum 2's install has its
    presets one level down from the library root, under Presets/, next to
    Tables/ and Samples/. Try both so the path in a report can be pasted in.
    """
    roots = []
    for root, _ in LIBRARIES:
        roots.append(root)
        roots.append(os.path.join(root, "Presets"))
    return roots


def resolve(target):
    if os.path.isfile(target):
        return os.path.abspath(target)
    for root in library_roots():
        candidate = os.path.join(root, target)
        if os.path.isfile(candidate):
            return candidate
    return None


def find_running():
    for inst in osx.discover():
        return inst
    return None


def describe(inst, started):
    """One line saying exactly which binary answered - the identity of the
    instance is the thing that makes a run believable or worthless."""
    print("instance: pid %d port %d controls %s version %s (%s)"
          % (inst.pid, inst.port, inst.info.get("controls"),
             inst.info.get("version"),
             "launched by this run" if started else "pre-existing, NOT verified "
             "to be the current build"))


def explain(client, target, args):
    path = resolve(target)
    if path is None:
        print("cannot find %r in any library:" % target)
        for root in library_roots():
            print("  %s" % root)
        return 2

    reply = client.import_preset(path)
    print("preset : %s" % os.path.basename(path))
    if reply.get("preset"):
        print("loaded : %s" % reply["preset"])
    print("ok     : %s" % reply.get("ok"))

    for key in ("dropped", "missing"):
        values = reply.get(key) or []
        print("%-8s: %d" % (key, len(values)))
        for v in values:
            print("           %s" % v)

    notes = reply.get("notes") or []
    if args.grep:
        notes = [n for n in notes if args.grep.lower() in n.lower()]
        print("notes  : %d matching %r" % (len(notes), args.grep))
    else:
        print("notes  : %d" % len(notes))
    if args.limit:
        notes = notes[:args.limit]
    for n in notes:
        print("           %s" % n)
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("preset", nargs="+",
                        help="path, or a path relative to a preset library")
    parser.add_argument("--grep", default=None, help="only show notes containing this")
    parser.add_argument("--limit", type=int, default=0, help="cap the notes printed (0 = all)")
    parser.add_argument("--attach", action="store_true",
                        help="reuse a live instance instead of launching a fresh "
                             "standalone; the build it holds is not checked")
    args = parser.parse_args()

    started = False
    proc = None
    inst = find_running() if args.attach else None
    if args.attach and inst is None:
        print("--attach given but nothing is listening; launching instead")
    if inst is not None:
        describe(inst, False)
    else:
        kill()
        time.sleep(1.0)
        proc, inst = S.launchStandalone()
        started = True
        describe(inst, True)

    status = 0
    try:
        with osx.connect(pid=inst.pid) as client:
            for i, target in enumerate(args.preset):
                if i:
                    print()
                status = max(status, explain(client, target, args))
        return status
    finally:
        if started and proc is not None:
            kill()


if __name__ == "__main__":
    sys.exit(main())
