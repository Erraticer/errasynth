"""Put a wavetable *inside* a Serum 1 .fxp, the way Serum's own presets do.

    python tools/fxp_embed_table.py <in.fxp> <tables.wav> <out.fxp> [--keep-ref] [--no-tail]

Why
---
A Serum .fxp names its tables by path, never by content: three fixed 512-byte
text slots at 0x3C08 (osc A), 0x3E08 (osc B), 0x4008 (noise).  Export therefore
has to write a .wav next to the library and point at it - that is the shipped
path (_notes/reports/fxp_wavetable_export.md).

Serum's own files also carry a second zlib stream after the parameter chunk.
Measured over 3689 presets on this machine:
  * every file with both osc refs filled has an *empty* second stream (1838);
  * every file with an empty ref has data there.
  * that data is 8192-byte multiples for 1447 of them = 2048 samples x float32
    x N frames (256-frame: 61, 257-frame: 53, 512-frame: 56, largest 257).
So the second stream is the wavetable, stored raw, its frame count implied by
its length - which means an export could ship one self-contained file instead of
a sidecar .wav.  This tool builds such a file out of a normal export, so the
"does Serum accept it" question can be answered with one preset load instead of
a guess.

Layout written (all little-endian except the container sizes):
    'CcnK' [BE total] 'FPCh' [1] 'XfsX' [1] [1] name[28] [BE z1 len] z1 z2 [LE z1 len]
    z1 = zlib(parameter chunk)   z2 = zlib(raw float32 frames)   tail = z1's compressed size

Options
    --keep-ref   leave the ref slots as they are (tests whether embedded data
                 wins over a path, instead of only filling the empty case)
    --no-tail    omit the trailing length word (Serum's files always have it)
"""
import os
import struct
import sys
import zlib


def read_wav_float32(path):
    """Samples of a wavetable .wav as raw little-endian float32 bytes."""
    b = open(path, "rb").read()
    if b[:4] != b"RIFF" or b[8:12] != b"WAVE":
        raise SystemExit("not a RIFF/WAVE file: " + path)
    i, fmt, data = 12, None, None
    while i + 8 <= len(b):
        cid = b[i:i + 4]
        size = struct.unpack("<I", b[i + 4:i + 8])[0]
        body = b[i + 8:i + 8 + size]
        if cid == b"fmt ":
            fmt = struct.unpack("<HHIIHH", body[:16])
        elif cid == b"data":
            data = body
        i += 8 + size + (size & 1)
    if fmt is None or data is None:
        raise SystemExit("wav has no fmt/data chunk")
    tag, ch, rate, _avg, _align, bits = fmt

    if tag == 3 and bits == 32:                       # already what we need
        raw = data
    elif tag == 1 and bits == 16:                     # widen, keep it normalised
        n = len(data) // 2
        vals = struct.unpack("<%dh" % n, data[:n * 2])
        raw = struct.pack("<%df" % n, *[v / 32768.0 for v in vals])
    else:
        raise SystemExit(f"unsupported wav: tag={tag} bits={bits}")

    if ch > 1:                                        # Serum tables are mono
        n = len(raw) // 4
        vals = struct.unpack("<%df" % n, raw)
        raw = struct.pack("<%df" % (n // ch), *vals[0::ch])

    frames = len(raw) // (2048 * 4)
    if frames * 2048 * 4 != len(raw):
        raise SystemExit(f"{os.path.basename(path)}: {len(raw)} bytes is not a "
                         f"whole number of 2048-sample frames")
    return raw, frames


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    flags = {a for a in argv[1:] if a.startswith("--")}
    if len(args) != 3:
        print(__doc__)
        return 2
    src, wav, dst = args
    keep_ref = "--keep-ref" in flags
    write_tail = "--no-tail" not in flags

    orig = open(src, "rb").read()
    if orig[:4] != b"CcnK" or orig[8:12] != b"FPCh":
        raise SystemExit("not a VST2 FXP: " + src)

    d = zlib.decompressobj()
    chunk = bytearray(d.decompress(orig[0x3C:]))
    if not chunk:
        raise SystemExit("empty parameter chunk")
    payload_rest = d.unused_data          # the sidecar-ref .fxp has nothing here
    if payload_rest:
        print(f"note: source already had {len(payload_rest)} trailing bytes; they are replaced")

    embed, frames = read_wav_float32(wav)
    if keep_ref:
        refs = (bytes(chunk[0x3C08:0x3C08 + 512]).split(b"\x00")[0].decode("ascii", "replace"),
                bytes(chunk[0x3E08:0x3E08 + 512]).split(b"\x00")[0].decode("ascii", "replace"))
    else:
        refs = (None, None)
        chunk[0x3C08:0x3C08 + 512] = b"\x00" * 512
        chunk[0x3E08:0x3E08 + 512] = b"\x00" * 512

    z1 = zlib.compress(bytes(chunk), 6)
    z2 = zlib.compress(embed, 6)

    head = bytearray(orig[:0x3C])
    total = 0x3C + len(z1) + len(z2) + (4 if write_tail else 0)
    head[4:8] = struct.pack(">I", total)
    head[0x38:0x3C] = struct.pack(">I", len(z1))

    out = bytes(head) + z1 + z2 + (struct.pack("<i", len(z1)) if write_tail else b"")
    open(dst, "wb").write(out)

    print(f"source   {src}  ({len(orig)} bytes)")
    print(f"table    {wav}  ({frames} frames x 2048, raw float32)")
    print(f"refs     {'kept: ' + str(refs) if keep_ref else 'cleared (A and B)'}")
    print(f"written  {dst}  ({len(out)} bytes)")
    print(f"  chunk zlib {len(z1)}   embed zlib {len(z2)}   tail {'yes' if write_tail else 'no'}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
