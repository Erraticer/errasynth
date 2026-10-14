"""Is the preset library *every* root the synth can see, uniquely named, and loadable?

The library is not one folder.  It is the synth's own tree under
Documents\\ErraSynth\\Presets plus up to three libraries that already live on the
machine - Serum 1, Serum 2 and Vital - found where they are and indexed in place,
never copied (Serum's own folder is 1.4 GB and a copy would be stale the next
time Xfer shipped anything).

Four things about it are easy to get wrong, and each was wrong at some point:

  * the folder was only ever scanned one level deep, so a library of subfolders
    looked empty;
  * the browser read whatever folder the last save or load happened to touch
    instead of this one;
  * a preset was named by its bare file name, so two packs that both contain a
    "Bass" produced two identical menu entries with no way to tell them apart;
  * the three external-directory helpers existed but were wired only to the AI's
    `library` command, so `preset list` / `preset load` - the commands the
    browser and the AI page actually share - could not reach a single foreign
    preset.

This drives the *same* command the AI page uses, over the control port, so it
also answers "do the menu and the AI agree about what the library is".

    python verify_preset_library.py                 # installed build, then C:\\osb
    python verify_preset_library.py --exe <path>    # a specific binary

Expectation: the synth's own root always present and first; every other root a
real directory; the counts per root adding up to the total; names of the form
`<library>/<path-within-it>` with no collisions; the `library` filter and the
`limit`/`offset` page both true slices of the one ordered list; and a load that
succeeds by display name, by path-relative-to-root, and by bare file name -
including one from a foreign root, which is the whole point of the change.  A
load of a name that does not exist must fail, and a just-saved preset must be
visible on the very next list.

Requires the control-port client in this folder.  Shoots the Standalone build,
so nothing else may be using it.
"""
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import errasynth_client as osx  # noqa: E402
import erra_procs as ep  # noqa: E402


def _pick_exe():
    """Installed build first, then the main build tree - the same order as
    scripts/_acceptance.py, so neither script can quietly test a stale binary."""
    for path in (r"D:/errasynth/ErraSynth.exe",
                 r"C:/osb/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe"):
        if os.path.isfile(path):
            return path
    return r"D:/errasynth/ErraSynth.exe"


EXE = os.environ.get("ERRA_EXE") or _pick_exe()

OWN_ROOT = "ErraSynth"          # the one root that is never conditional
OWN_DIR = os.path.join("Documents", "ErraSynth", "Presets")


def kill():
    #  By path, not by name, and by *this run's* path: --exe can point the file
    #  at either binary, so the sweep has to follow EXE rather than the name
    #  (tools/erra_procs.py explains why a by-name sweep is wrong here).
    ep.kill_instances_of(EXE)
    time.sleep(1.0)


def main():
    global EXE
    while len(sys.argv) > 1:
        arg = sys.argv.pop(1)
        if arg == "--exe" and len(sys.argv) > 1:
            EXE = sys.argv.pop(1)
        else:
            print("unknown argument: %s" % arg)
            return 2

    print("exe      :", EXE)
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
        if not r.get("ok", False):
            print("FAIL: preset list refused: %s" % r.get("error"))
            return 1

        directory = r.get("dir") or ""
        roots = r.get("roots") or []
        files = r.get("files") or []
        names = [f.get("name") or "" for f in files]
        libs = [f.get("library") or "" for f in files]

        print("dir      :", directory)
        print("roots    : %d  %s" % (len(roots),
                                     ", ".join("%s(%s)" % (x.get("name"), x.get("dir"))
                                               for x in roots)))
        print("count    :", len(files))
        print("unique   :", len(set(names)))
        print("collision:", len(names) - len(set(names)))

        owner = [(x.get("name") or "", x.get("dir") or "") for x in roots]
        root_names = [n for n, _ in owner]
        per_library = {}
        for f in files:
            per_library.setdefault(f.get("library") or "", []).append(f)
        print("by root  :", ", ".join("%s=%d" % (n, len(per_library.get(n, [])))
                                      for n in root_names))

        for f in files[:3]:
            print("    %-46s | %s" % (f.get("name"), f.get("path")))

        problems = []

        # --- the root that must always be there -----------------------------
        if OWN_DIR not in directory and OWN_DIR.replace("\\", "/") not in directory:
            problems.append("library is not under %s: %r" % (OWN_DIR, directory))
        if not owner or owner[0][0] != OWN_ROOT:
            problems.append("own root is not first: %r" % (root_names,))
        elif os.path.normcase(owner[0][1]) != os.path.normcase(directory):
            problems.append("own root dir %r != reported dir %r"
                            % (owner[0][1], directory))
        for name, d in owner:
            if not os.path.isdir(d):
                problems.append("root %r is not a directory: %r" % (name, d))

        # --- the shape of every entry ---------------------------------------
        if len(files) < 20:
            problems.append("only %d presets: the scan is probably not recursive"
                            % len(files))
        if len(set(names)) != len(names):
            problems.append("%d display names collide"
                            % (len(names) - len(set(names))))
        unknown = sorted(set(libs) - set(root_names))
        if unknown:
            problems.append("entries from undeclared libraries: %r" % (unknown,))
        bad_prefix = [f for f in files
                      if not (f.get("name") or "").startswith(
                          (f.get("library") or "") + "/")]
        if bad_prefix:
            problems.append("%d names do not start with '<library>/': e.g. %r"
                            % (len(bad_prefix), bad_prefix[0].get("name")))
        backslashes = [f for f in files if "\\" in (f.get("path") or "")]
        if backslashes:
            problems.append("%d paths use backslashes: e.g. %r"
                            % (len(backslashes), backslashes[0].get("path")))

        # --- every root is accounted for, and the counts add up --------------
        if (r.get("total") or 0) != len(files):
            problems.append("total %r but %d files came back unfiltered"
                            % (r.get("total"), len(files)))
        root_sum = sum((x.get("count") or 0) for x in roots)
        if root_sum != len(files):
            problems.append("root counts sum to %d, not the %d entries"
                            % (root_sum, len(files)))
        print("total    : %s  (root counts sum to %d)" % (r.get("total"), root_sum))

        # --- the library filter is a subset, not a second scanner -----------
        # Checked against every root that has anything in it, so a filter that
        # quietly ignores its argument cannot pass by luck on one of them.
        for lib in root_names:
            want = per_library.get(lib, [])
            if not want:
                continue
            fr = client.raw({"cmd": "preset", "action": "list", "library": lib})
            got = fr.get("files") or []
            print("filter   : library=%-10s -> %d of %d, matched=%r"
                  % (lib, len(got), len(want), fr.get("matched")))
            if len(got) != len(want):
                problems.append("library=%s returned %d, unfiltered had %d"
                                % (lib, len(got), len(want)))
            stray = {f.get("library") for f in got} - {lib}
            if stray:
                problems.append("library=%s leaked %r" % (lib, sorted(stray)))
            if (fr.get("matched") or 0) != len(want):
                problems.append("library=%s: matched %r, the unfiltered scan had %d"
                                % (lib, fr.get("matched"), len(want)))

        # --- `limit`/`offset` page the same ordered list --------------------
        # The AI's preset_list sends a limit, because the unfiltered reply is
        # ~7900 entries of JSON and half a megabyte went into a model's context.
        # A page must be a slice of the one list, not a second scan with its own
        # idea of the order - otherwise a caller paging through sees repeats and
        # misses entries.
        p1 = client.raw({"cmd": "preset", "action": "list", "limit": 5})
        p2 = client.raw({"cmd": "preset", "action": "list", "limit": 5, "offset": 5})
        want1 = [f.get("name") for f in files[:5]]
        want2 = [f.get("name") for f in files[5:10]]
        got1 = [f.get("name") for f in (p1.get("files") or [])]
        got2 = [f.get("name") for f in (p2.get("files") or [])]
        print("paging   : limit=5 -> %d, offset=5 -> %d, first=%r"
              % (len(got1), len(got2), got1[0] if got1 else None))
        if got1 != want1:
            problems.append("limit=5 is not the head of the list: %r vs %r"
                            % (got1, want1))
        if got2 != want2:
            problems.append("offset=5 does not continue the list: %r vs %r"
                            % (got2, want2))
        if set(got1) & set(got2):
            problems.append("page 2 repeats page 1")
        if (p2.get("offset") or 0) != 5:
            problems.append("offset not echoed back: %r" % p2.get("offset"))

        # Paging composes with the filter, which is the pair a caller actually
        # uses: name a library, then walk it.
        big = max(root_names, key=lambda n: len(per_library.get(n, [])))
        fp = client.raw({"cmd": "preset", "action": "list",
                         "library": big, "limit": 3})
        if len(fp.get("files") or []) != 3:
            problems.append("library+limit returned %d, wanted 3"
                            % len(fp.get("files") or []))
        if (fp.get("matched") or 0) != len(per_library.get(big, [])):
            problems.append("library+limit: matched %r, expected %d"
                            % (fp.get("matched"), len(per_library.get(big, []))))

        # --- loading, by each of the three accepted spellings ---------------
        def try_load(label, name):
            lr = client.raw({"cmd": "preset", "action": "load", "name": name})
            ok = lr.get("ok", False)
            print("load %-9s %-52r -> ok=%s preset=%r"
                  % (label, name, ok, lr.get("preset")))
            if not ok:
                problems.append("%s load failed: %s (%r)"
                                % (label, lr.get("error"), name))
            return ok, lr

        first = files[0]
        try_load("by-name", first.get("name"))
        try_load("by-path", first.get("path"))

        base = os.path.basename(first.get("path") or "")
        if base:
            try_load("by-file", base)

        # The point of the change: a preset that lives in someone else's
        # library, loaded by the name `list` gave us.  Without the foreign
        # roots this is the one that cannot work.
        foreign = next((f for f in files if (f.get("library") or "") != OWN_ROOT), None)
        if foreign is None:
            problems.append("no foreign-root preset to load - is Serum/Vital installed?")
        else:
            ok, lr = try_load("foreign", foreign.get("name"))
            if ok and not (lr.get("preset") or "").strip():
                problems.append("foreign load reported ok but the engine has no preset name")
            if ok and (lr.get("library") or "") != foreign.get("library"):
                problems.append("foreign load landed in %r, expected %r"
                                % (lr.get("library"), foreign.get("library")))

        # --- a save is visible at once, not after the cache window ----------
        # The scanner caches, and it is keyed on the roots, so a file appearing
        # inside an unchanged root is invisible to it until the age limit runs
        # out.  savePreset() therefore drops the cache itself.  The two lists
        # below are milliseconds apart and the limit is seconds, so if the
        # invalidation were missing this would see no change at all.
        own_dir = os.path.join(os.path.expanduser("~"), "Documents",
                               "ErraSynth", "Presets")
        tmp = os.path.join(own_dir, "__verify_preset_library_tmp.errasynth")
        try:
            before = len([f for f in files if (f.get("library") or "") == OWN_ROOT])
            sr = client.raw({"cmd": "save", "path": tmp})       # top-level cmd, not a preset action
            print("save               %-52r -> ok=%s" % (os.path.basename(tmp),
                                                         sr.get("ok")))
            if not sr.get("ok", False):
                problems.append("preset save failed: %s" % sr.get("error"))
            else:
                after = client.raw({"cmd": "preset", "action": "list"})
                own_now = [f for f in (after.get("files") or [])
                           if (f.get("library") or "") == OWN_ROOT]
                print("own root           %d -> %d after save (expect +1)"
                      % (before, len(own_now)))
                if len(own_now) != before + 1:
                    problems.append("a just-saved preset did not appear at once "
                                    "(%d -> %d): the scan cache was not invalidated"
                                    % (before, len(own_now)))
        finally:
            if os.path.isfile(tmp):
                os.remove(tmp)

        # --- negative control: a name that does not exist must not "succeed" -
        bogus = client.raw({"cmd": "preset", "action": "load",
                            "name": "__no_such_preset_9f3a__"})
        print("load %-9s %-52r -> ok=%s"
              % ("bogus", "__no_such_preset_9f3a__", bogus.get("ok")))
        if bogus.get("ok", True):
            problems.append("loading a name that does not exist reported success")

        print()
        if problems:
            for p in problems:
                print("FAIL:", p)
            rc = 1
        else:
            print("PASS: %d roots, %d presets, unique names, filter honest, "
                  "foreign roots loadable, saves visible at once, bogus name refused"
                  % (len(roots), len(files)))
    finally:
        if client is not None:
            client.close()
        kill()
    return rc


if __name__ == "__main__":
    sys.exit(main())
