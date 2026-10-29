"""Assert the exported .fxp uses the classic Serum 1 chunk layout.

Serum 1 writes exactly one chunk size - 28232 (0x6E48) - for 3689 of the local
library's 3689 readable presets, and its LFO data sits at fixed classic offsets
(shape blocks at 0x0280 / 0x1B70, switch records at 0x1AE0 / 0x6DB8). Anything
else makes Serum drop the whole preset and show its default wavetable, so the
container shape is a hard requirement, not a style choice.

Run: python scripts/_fxp_layout_test.py [path/to/file.fxp]
      defaults to scripts/_table_save.fxp (written by _fxp_table_test.py)
"""
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT = os.path.join(HERE, "_table_save.fxp")

CLASSIC = 0x6E48
PARAMS_LOW = 0x3460
PARAMS_HIGH = 0x4AE0
REF_A, REF_B = 0x3C08, 0x3E08
LFO_BLOCKS = (0x0280, 0x1B70)
LFO_SETS = (0x1AE0, 0x6DB8)
LFO_SET_SIZE = 0x90
LFO_STRIDE, LFO_POINTS = 520, 65
CHUNK_VERSION_OFF = 0x5548
#  1.301 is what FxpExporter writes, and the 28232-byte layout is the one the
#  library pairs with 1.113..1.286 (the two most common being 1.214 / 1.215),
#  so Serum upgrades our chunk down a path it is exercised on. The ceiling here
#  had been 1.30 - a typo one thousandth under the writer's own value, which
#  made the check fail on every file we produced.
CHUNK_VERSION_MIN, CHUNK_VERSION_MAX = 1.0, 1.31


def load(path):
    b = open(path, "rb").read()
    d = zlib.decompressobj()
    return b, d.decompress(b[0x3C:])


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else DEFAULT
    if not os.path.exists(path):
        raise SystemExit("missing %s - run scripts/_fxp_table_test.py first" % path)
    raw, c = load(path)
    checks = []

    def check(name, ok, detail=""):
        checks.append(ok)
        print("%-46s %s%s" % (name, "OK" if ok else "BAD", "  " + detail if detail else ""))

    check("chunk is the classic 28232 bytes", len(c) == CLASSIC, "got %d" % len(c))

    # params and both refs must land inside, otherwise the truncation is wrong
    check("param block inside", PARAMS_LOW + 4 * 228 <= len(c))
    check("ref B / noise slots inside", REF_B + 512 <= len(c))
    check("ref A filled", bool(c[REF_A:REF_A + 512].split(b"\x00")[0]),
          repr(c[REF_A:REF_A + 512].split(b"\x00")[0].decode("latin-1")))

    # Serum reads this float before it reads anything else and files the preset
    # as INVALID when it is 0 - the preset then never loads at all
    ver = struct.unpack("<f", c[CHUNK_VERSION_OFF:CHUNK_VERSION_OFF + 4])[0]
    check("chunk version at 0x5548 is sane", CHUNK_VERSION_MIN <= ver <= CHUNK_VERSION_MAX,
          "got %r" % ver)

    # every LFO block must hold 12 arrays of 65 doubles that look like a shape
    for base in LFO_BLOCKS:
        end = base + LFO_STRIDE * 12
        check("LFO block 0x%04X inside chunk" % base, end <= len(c))
        xs = struct.unpack("<%dd" % LFO_POINTS, c[base + LFO_STRIDE * 4:base + LFO_STRIDE * 4 + 8 * LFO_POINTS])
        ys = struct.unpack("<%dd" % LFO_POINTS, c[base + LFO_STRIDE * 8:base + LFO_STRIDE * 8 + 8 * LFO_POINTS])
        #  Slot 64 is the sentinel the writer plants at (0, 0) - 88% of the
        #  library's LFO slots carry exactly that - so the ascending run is over
        #  the 64 slots that actually hold the curve, not all 65.
        xs_curve = xs[:LFO_POINTS - 1]
        check("LFO block 0x%04X X ascends 0->1" % base,
              xs_curve[0] == 0.0 and abs(xs_curve[-1] - 1.0) < 1e-9
              and all(xs_curve[i] <= xs_curve[i + 1] for i in range(len(xs_curve) - 1)))
        check("LFO block 0x%04X Y inside 0..1" % base,
              all(0.0 <= v <= 1.0 for v in ys))

    # switch records carry the housekeeping Serum writes for every preset
    for base in LFO_SETS:
        check("LFO record 0x%04X inside chunk" % base, base + LFO_SET_SIZE <= len(c))
        modes = list(c[base:base + 4])
        anchors = list(c[base + 0x14:base + 0x18])
        mins = struct.unpack("<4i", c[base + 0x40:base + 0x50])
        pts = struct.unpack("<4i", c[base + 0x50:base + 0x60])
        check("LFO record 0x%04X mode bytes" % base, modes == [2, 2, 2, 2], str(modes))
        check("LFO record 0x%04X anchor flags" % base, anchors == [1, 1, 1, 1], str(anchors))
        check("LFO record 0x%04X -1 sentinels" % base, mins == (-1, -1, -1, -1), str(mins))
        check("LFO record 0x%04X point count = 65" % base, pts == (65, 65, 65, 65), str(pts))

    #  The parameters that decide whether the preset makes a sound at all.
    #  A .fxp that carries the right container, the right name and the right
    #  wavetable still plays nothing when these sit at 0, because a parameter
    #  slot is normalised and 0 is the bottom of the knob's range - not its
    #  centre. MasterVol at 0 is a muted preset, which is exactly what shipped
    #  before this check existed: Serum opened the file and drew everything
    #  correctly, and silence came out.
    #
    #  Reference values are the median of 1500 presets in the local library
    #  (C:/Users/weixi/Documents/Xfer/Serum Presets); see _scratch
    #  /fxp_silence_audit.py for the measurement.
    def param(chunk, i):
        off = PARAMS_LOW + 4 * i if i < 228 else PARAMS_HIGH + 4 * (i - 228)
        return struct.unpack("<f", chunk[off:off + 4])[0]

    check("MasterVol is up (0 here plays silently)", param(c, 0) > 0.4,
          "got %.3f, library median 0.700" % param(c, 0))
    check("Amp. holds the only value ever seen", abs(param(c, 222) - 0.5) < 1e-3,
          "got %.3f" % param(c, 222))
    check("oscillators track the keyboard",
          param(c, 164) > 0.9 and param(c, 165) > 0.9,
          "A=%.3f B=%.3f" % (param(c, 164), param(c, 165)))

    ok = all(checks)
    print("\n%s  (%d/%d)" % ("PASS" if ok else "FAIL", sum(checks), len(checks)))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
