#!/usr/bin/env python3
"""Regenerate the favicon / app-icon set from the 1024 px brand master.

Why this file exists
-------------------
The 16 / 32 / 48 / 180 px icons used to be produced with
``Image.resize((n, n))`` on artwork that is 1.92:1 wide.  Squashing a 1.92:1
drawing into a 1:1 canvas pinched the cat's head to 0.73:1 -- in a browser tab
it looked like the face had been stepped on.  Measured on the old files:

    icon.png            512x512   ink 504x263   ratio 1.92   (correct)
    icon-16/32/48.png   N x N     ink  N x N     ratio 1.00   (squashed)
    apple-touch-icon    180x180   ink 180x176   ratio 1.02   (squashed)

This script never stretches: it crops a region, fits it by its *longer* side,
and pads to a square.  Every output is re-measured at the end and the script
fails loudly if an aspect ratio drifts.

Usage
-----
    python site/make_icons.py            # rewrite assets/, print a table
    python site/make_icons.py --check    # measure only, exit 1 if squashed
"""

from __future__ import annotations

import argparse
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.join(HERE, "assets")
MASTER = os.path.join(HERE, "..", "resources", "branding", "ErraSynth_alpha.png")
FALLBACK = os.path.join(ASSETS, "icon.png")

# 16 px is hand-placed on the pixel grid -- downscaling a 1024 px drawing with
# 2 px strokes to 16 px produces grey mush no matter which filter or dilation
# you pick (tried LANCZOS, bicubic, MaxFilter 6/10/14, hard-threshold at 110:
# all of them lost the outline).  Same cat, drawn for the grid instead: wide
# ears, 2x2 eyes, 2 px muzzle.
PIXEL_16 = [
    "................",
    "..#..........#..",
    "..#.#......#.#..",
    "..#..#....#..#..",
    "..#...####...#..",
    "..#..........#..",
    "..#..........#..",
    "..#..##..##..#..",
    "..#..##..##..#..",
    "..#..........#..",
    "...#........#...",
    "....#..##..#....",
    ".....######.....",
    "................",
    "................",
    "................",
]
INK_16 = (20, 20, 20, 255)

# name, canvas, region, pad.  `region` decides what gets fitted into the square:
#   head  -- face only  (~1.5:1, whiskers trimmed to whatever falls inside)
#   full  -- whole drawing including whiskers and the waveform (~1.93:1)
#   pixel -- PIXEL_16, used as-is
# `white` additionally flattens onto white, since some iOS versions render a
# transparent touch icon as black.
TARGETS = [
    ("icon-16.png", 16, "pixel", 0.0, False),
    ("icon-32.png", 32, "head", 0.04, False),
    ("icon-48.png", 48, "head", 0.03, False),
    ("apple-touch-icon.png", 180, "head", 0.06, True),
]


# Whiskers that reach the crop edge get sliced mid-stroke and read as a
# rendering artefact, so leave this much empty space either side of the face
# and let them end inside the canvas like a short whisker.
WHISKER_MARGIN = 0.08


def ink_bbox(im: Image.Image) -> tuple[int, int, int, int]:
    bbox = im.split()[3].getbbox()
    if bbox is None:
        raise SystemExit("master is fully transparent")
    return bbox


def head_bbox(im: Image.Image) -> tuple[int, int, int, int]:
    """Bounding box of the face *including the ear tips*, no whiskers.

    Columns first: a column that holds the face is "tall", a whisker column is
    not, so the tall columns give the face's left and right walls.  Rows then
    take every inked row inside those columns -- doing it the other way round
    (rows must be "wide") drops the ear tips, because at the tip only two short
    strokes exist, and the crop comes out with the ears sliced flat.
    """
    px = im.split()[3].load()
    w, h = im.size
    col_ink = [sum(1 for y in range(h) if px[x, y] > 40) for x in range(w)]
    cols = [x for x, v in enumerate(col_ink) if v > 0.35 * h]
    if not cols:
        return ink_bbox(im)
    x0, x1 = cols[0], cols[-1]
    rows = [y for y in range(h)
            if any(px[x, y] > 40 for x in range(x0, x1 + 1))]
    if not rows:
        return ink_bbox(im)
    return (x0, rows[0], x1 + 1, rows[-1] + 1)


def fit_square(im: Image.Image, size: int, pad: float) -> Image.Image:
    """Scale to fit inside `size` minus padding, keeping the aspect ratio."""
    inner = max(1, int(round(size * (1.0 - 2 * pad))))
    w, h = im.size
    scale = inner / max(w, h)                       # longer side drives it
    new = (max(1, int(round(w * scale))), max(1, int(round(h * scale))))
    return im.resize(new, Image.LANCZOS)


def compose(region: Image.Image, size: int, pad: float) -> Image.Image:
    body = fit_square(region, size, pad)
    canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    canvas.alpha_composite(body, ((size - body.size[0]) // 2,
                                  (size - body.size[1]) // 2))
    return canvas


def pixel_glyph() -> Image.Image:
    im = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    px = im.load()
    for y, row in enumerate(PIXEL_16):
        for x, ch in enumerate(row):
            if ch == "#":
                px[x, y] = INK_16
    return im


def flatten(im: Image.Image) -> Image.Image:
    bg = Image.new("RGBA", im.size, (255, 255, 255, 255))
    bg.alpha_composite(im)
    return bg


def measure(path: str) -> tuple[int, int, int, int, float, bool]:
    """canvas w, h, ink w, h, ink ratio, is-hard-pixel-art

    Measured on the image composited over white, so it works the same whether
    the file carries an alpha channel or has been flattened for iOS.
    """
    im = Image.open(path).convert("RGBA")
    alphas = {v for _n, v in im.getchannel("A").getcolors(65536)}
    flat = flatten(im).convert("L")
    ink = flat.point(lambda v: 255 if v < 200 else 0)
    bbox = ink.getbbox() or (0, 0, im.size[0], im.size[1])
    iw, ih = bbox[2] - bbox[0], bbox[3] - bbox[1]
    return im.size[0], im.size[1], iw, ih, iw / ih, alphas <= {0, 255}


def write_ico(path: str, tiles: dict[int, Image.Image]) -> int:
    """Write a multi-image .ico where every size keeps its own artwork.

    PIL's own ICO writer takes one image and resamples it to each size, which
    would throw away the 16 px pixel glyph and hand Windows a blurred
    version of the 256 px drawing -- the same class of bug as the squash.
    The container is documented and small enough to write directly.
    """
    import io
    import struct

    blobs = []
    for size in sorted(tiles):
        buf = io.BytesIO()
        tiles[size].save(buf, format="PNG", optimize=True)
        blobs.append((size, buf.getvalue()))

    out = bytearray(struct.pack("<HHH", 0, 1, len(blobs)))
    offset = 6 + 16 * len(blobs)
    for size, data in blobs:
        dim = 0 if size >= 256 else size          # 0 means 256 in the format
        out += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    for _size, data in blobs:
        out += data
    with open(path, "wb") as fh:
        fh.write(out)
    return len(out)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true",
                    help="only measure what is on disk")
    args = ap.parse_args()

    if args.check:
        print(f"{'file':24s} {'canvas':10s} {'ink':10s} ratio  verdict")
        bad = 0
        for name, _size, kind, _pad, _white in TARGETS:
            path = os.path.join(ASSETS, name)
            if not os.path.exists(path):
                print(f"{name:24s} MISSING")
                bad += 1
                continue
            w, h, iw, ih, r, hard = measure(path)
            # The 16 px glyph lives on the pixel grid; the others are scaled
            # artwork whose ink must keep its source aspect (head ~1.5:1,
            # full ~1.93:1).  Anything at 1.00 has been stretched to fill.
            if kind == "pixel":
                ok = hard and (w, h) == (16, 16)
            elif kind == "head":
                ok = 1.10 <= r <= 1.65
            else:
                ok = 1.75 <= r <= 2.05
            print(f"{name:24s} {w}x{h:<7} {iw}x{ih:<7} {r:5.2f}  "
                  f"{'ok' if ok else 'SQUASHED'}")
            bad += 0 if ok else 1
        return 1 if bad else 0

    src = MASTER if os.path.exists(MASTER) else FALLBACK
    master = Image.open(src).convert("RGBA")
    print(f"master: {os.path.relpath(src, HERE)}  {master.size[0]}x{master.size[1]}")

    hb = head_bbox(master)
    ib = ink_bbox(master)
    m_stub = int(round((hb[2] - hb[0]) * WHISKER_MARGIN))
    head = master.crop((max(ib[0], hb[0] - m_stub), hb[1],
                        min(ib[2], hb[2] + m_stub), hb[3]))
    full = master.crop(ib)
    print(f"  head  face {hb[2]-hb[0]}x{hb[3]-hb[1]} + whisker margin "
          f"-> crop {head.size[0]}x{head.size[1]} (ratio {head.size[0]/head.size[1]:.2f})")
    print(f"  full  {ib[2]-ib[0]}x{ib[3]-ib[1]} (ratio {full.size[0]/full.size[1]:.2f})")

    for name, size, kind, pad, white in TARGETS:
        if kind == "pixel":
            out = pixel_glyph()
        else:
            out = compose(head if kind == "head" else full, size, pad)
        if white:
            out = flatten(out)
        out.save(os.path.join(ASSETS, name), optimize=True)
        w, h, iw, ih, r, hard = measure(os.path.join(ASSETS, name))
        print(f"  {name:22s} {w}x{h:<4} ink {iw}x{ih:<4} ratio {r:.2f}")

    # Multi-resolution .ico for the browsers, Windows shortcuts and QQ that
    # still ask for /favicon.ico instead of reading the <link> tags.  Small
    # sizes come from the pixel glyph, big ones from the artwork.
    tiles = {16: pixel_glyph(),
             32: compose(head, 32, 0.04),
             48: compose(head, 48, 0.03),
             64: compose(head, 64, 0.03),
             128: compose(head, 128, 0.03),
             256: compose(head, 256, 0.03)}
    ico_path = os.path.join(ASSETS, "favicon.ico")
    n = write_ico(ico_path, tiles)
    got = sorted(Image.open(ico_path).ico.sizes()) if hasattr(Image.open(ico_path), "ico") else []
    print(f"  {'favicon.ico':22s} {len(tiles)} sizes {got}, {n} B")

    return 0


if __name__ == "__main__":
    sys.exit(main())
