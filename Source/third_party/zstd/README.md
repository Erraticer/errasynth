zstd 1.5.6 -- decompress-only subset
====================================

Why this exists
---------------
Serum 2 stores its presets (.SerumPreset) as:

    "XferJson\0"  uint64 jsonLen  json  uint32 rawSize  uint32 encoding(2=zstd)  zstd frame

Opening such a file inside the plugin therefore needs a zstd decoder.  Vital,
JUCE and the vendored nlohmann json all ship without one, so the decoder is
staged here.

What is staged
--------------
Only the decoding half of zstd: `lib/decompress/*` plus `lib/common/*`
(10 `.c` + 21 `.h`).  The compressor, dictionary builder and legacy format
readers (zstd_v01..v07) are deliberately omitted -- the plugin never
compresses and Serum 2 does not write legacy frames.

    zstd_decompress.c  zstd_decompress_block.c  zstd_ddict.c
    huf_decompress.c   fse_decompress.c         entropy_common.c
    zstd_common.c      error_private.c          xxhash.c  debug.c

No `.S` units are staged, so the build defines `ZSTD_DISABLE_ASM` and uses the
portable C path (see CMakeLists.txt).

Provenance
----------
Upstream: https://github.com/facebook/zstd (tag v1.5.6).
Obtained from the gitee mirror archive of that tag, which unpacks the `lib/`
tree in flattened form -- hence the flat includes in these files.
`zstd.h` sha256 = ef708b7f9441b72b8be0c54ab832378ac2ed012d4652d63151248aed6f1d1a27

Verified standalone: a small test program walked a real .SerumPreset container
and decompressed its frame to exactly the byte count the container declares
(8/8 presets matched).

License
-------
BSD 3-Clause OR GPLv2, at your option -- see LICENSE and ZSTD_LICENSE in this
directory.  ErraSynth is GPLv3, which is compatible with the GPLv2 branch.
