"""What is inside a Serum 2 FX module that has no Vital counterpart?

The converter reports "unsupported: <module> dropped" while it runs, but that
says nothing about what the module *was*, and the module is the specification
for adding it.  This reads .SerumPreset files straight off disk (XferJson
container -> zstd -> CBOR -> JSON, no plugin involved) and reports, per module
type, every parameter that appears in real presets together with the range of
values it actually takes.

That is the input for writing the DSP: kParamShift spanning 0..1 tells you the
control is normalised, spanning -5000..5000 tells you it is Hz.

    python tools/missing_modules.py                   # everything not supported
    python tools/missing_modules.py Bode              # just matches on the name
    python tools/missing_modules.py --all             # include supported modules
    python tools/missing_modules.py --dump FXBode     # raw JSON of one instance

Reading the presets is offline and takes a few seconds for the whole library, so
this is the cheap way to answer "what does this module have?" - far cheaper than
adding a probe to the plugin and rebuilding.
"""

import argparse
import glob
import json
import os
import struct
import sys
from collections import defaultdict

DOCS = os.path.join(os.path.expanduser("~"), "Documents", "Xfer")
S2_LIBRARY = os.environ.get("OPEN_SYNTH_SERUM2_DIR") or os.path.join(
    DOCS, "Serum 2 Presets")
PRESET_DIR = os.path.join(S2_LIBRARY, "Presets")

MAGIC = b"XferJson\x00"

# Keep in step with the dispatch in Source/FxpVitalFx2.h convertFxRacks(): the
# names listed there are converted, anything else is dropped.  Splitters are in
# this list because they are not rendered as modules at all - their branches are
# flattened into the chain, which is a deliberate choice, not a gap.
SUPPORTED = {
    "FXDistortion", "FXFlanger", "FXPhaser", "FXChorus", "FXDelay", "FXComp",
    "FXReverb", "FXEQ", "FXFilter", "FXHyperD", "FXConv", "FXUtils", "FXBode",
}
FLATTENED = {"FXSplit", "FXSplitL", "FXSplit3", "FXSplitMS"}


def load(path):
    """Decode a .SerumPreset into its JSON document."""
    with open(path, "rb") as fh:
        raw = fh.read()
    if raw[:9] != MAGIC:
        raise ValueError("not an XferJson container")
    off = 9
    (jlen,) = struct.unpack_from("<Q", raw, off)
    off += 8
    meta = json.loads(raw[off:off + jlen].decode("utf-8"))
    off += jlen
    (usize,) = struct.unpack_from("<I", raw, off)
    off += 4
    (enc,) = struct.unpack_from("<I", raw, off)
    off += 4
    if enc != 2:
        raise ValueError("unknown body encoding %d" % enc)

    import zstandard
    import cbor2
    plain = zstandard.ZstdDecompressor().decompress(raw[off:])
    return meta, cbor2.loads(plain)


def modules(patch, rack):
    """Every module in one rack, as (name, position, plainParams, entry)."""
    root = patch.get("FXRack%d" % rack)
    if not isinstance(root, dict):
        return []
    fx = root.get("FX")
    if not isinstance(fx, list):
        return []

    out = []
    for position, entry in enumerate(fx):
        if not isinstance(entry, dict):
            continue
        name, params = None, {}
        for key, body in entry.items():
            if key.startswith("FX") and isinstance(body, dict):
                name = key
                plain = body.get("plainParams")
                if isinstance(plain, dict):
                    params = plain
                break
        if name is None:
            t = entry.get("type")
            if isinstance(t, int):
                name = "FXType%d" % t
        if name is not None:
            out.append((name, position, params, entry))
    return out


def scan():
    """module name -> observed data across the whole library."""
    stats = defaultdict(lambda: {"presets": set(), "instances": 0,
                                 "racks": defaultdict(int),
                                 "keys": defaultdict(lambda: {"min": None, "max": None,
                                                              "values": set()}),
                                 "empty": 0, "sample": None})
    files = sorted(glob.glob(os.path.join(PRESET_DIR, "**", "*.SerumPreset"),
                             recursive=True))
    failed = []
    for path in files:
        try:
            meta, doc = load(path)
        except Exception as exc:                      # noqa: BLE001 - report and move on
            failed.append((path, str(exc)))
            continue
        rel = os.path.relpath(path, PRESET_DIR)
        for rack in (0, 1, 2):
            for name, position, params, entry in modules(doc, rack):
                s = stats[name]
                s["presets"].add(rel)
                s["instances"] += 1
                s["racks"][rack] += 1
                if not params:
                    s["empty"] += 1
                    if s["sample"] is None:
                        s["sample"] = entry
                for key, value in params.items():
                    if key == "kParamEnable":
                        continue
                    slot = s["keys"][key]
                    if isinstance(value, (int, float)) and not isinstance(value, bool):
                        v = float(value)
                        slot["min"] = v if slot["min"] is None else min(slot["min"], v)
                        slot["max"] = v if slot["max"] is None else max(slot["max"], v)
                        if len(slot["values"]) < 24:
                            slot["values"].add(round(v, 4))
                    else:
                        slot["values"].add(json.dumps(value, sort_keys=True))
    return stats, files, failed


def report(stats, files, failed, pattern, show_all):
    print("%d presets read from %s" % (len(files), PRESET_DIR))
    if failed:
        print("%d could not be read:" % len(failed))
        for path, err in failed[:10]:
            print("   %s: %s" % (os.path.basename(path), err))

    names = sorted(stats)
    if pattern:
        lowered = pattern.lower()
        names = [n for n in names if lowered in n.lower()]
    if not show_all:
        names = [n for n in names if n not in SUPPORTED]

    # rack 1 and 2 are effect buses, and the converter only walks rack 0, so
    # every module there is missing for the same reason regardless of type.
    # That is one gap, not thirty, and it is called out once below rather than
    # repeated on every line.
    bus_only = [n for n in names if set(stats[n]["racks"]) - {0}
                and not stats[n]["racks"].get(0)]
    names = [n for n in names if n not in bus_only]

    print()
    for name in names:
        if name in FLATTENED:
            tag = "flattened"
        elif name in SUPPORTED:
            tag = "converted"
        else:
            tag = "MISSING"
        s = stats[name]
        rack0 = s["racks"].get(0, 0)
        buses = s["instances"] - rack0
        extra = "  + %d on effect buses" % buses if buses else ""
        print("%-22s %-10s %3d presets, %3d instances%s"
              % (name, tag, len(s["presets"]), s["instances"], extra))
        for key in sorted(s["keys"]):
            slot = s["keys"][key]
            if slot["min"] is None:
                values = sorted(slot["values"])
                shown = ", ".join(values[:6]) + (" ..." if len(values) > 6 else "")
                print("     %-22s enum/other  %s" % (key, shown))
            else:
                values = sorted(slot["values"])
                shown = ", ".join("%g" % v for v in values[:6])
                if len(values) > 6:
                    shown += " ..."
                print("     %-22s [%g .. %g]   %s" % (key, slot["min"], slot["max"], shown))
        if s["empty"]:
            print("     (%d instances carry no plainParams at all)" % s["empty"])
            if s["sample"] is not None:
                text = json.dumps(s["sample"], sort_keys=True)
                if len(text) > 500:
                    text = text[:500] + "..."
                print("      raw: %s" % text)
        print()

    if bus_only and not pattern:
        print("On effect buses only (rack 1/2), which the converter does not walk "
              "at all - a routing gap, not a per-module one:")
        print("   " + ", ".join(sorted(bus_only)))
        print()
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("pattern", nargs="?", default=None,
                        help="only modules whose name contains this")
    parser.add_argument("--all", action="store_true",
                        help="include modules the converter already handles")
    parser.add_argument("--dump", metavar="MODULE",
                        help="print the full raw JSON of the first matching module")
    args = parser.parse_args()

    if not os.path.isdir(PRESET_DIR):
        print("no preset library at %s" % PRESET_DIR)
        return 2

    stats, files, failed = scan()

    if args.dump:
        for path in sorted(glob.glob(os.path.join(PRESET_DIR, "**", "*.SerumPreset"),
                                     recursive=True)):
            _, doc = load(path)
            for rack in (0, 1, 2):
                for name, position, params, entry in modules(doc, rack):
                    if args.dump.lower() in name.lower():
                        print("== %s rack %d slot %d %s" % (
                            os.path.relpath(path, PRESET_DIR), rack, position, name))
                        print(json.dumps(entry, indent=2, sort_keys=True))
                        return 0
        print("no module matching %r" % args.dump)
        return 1

    report(stats, files, failed, args.pattern, args.all)
    return 0


if __name__ == "__main__":
    sys.exit(main())
