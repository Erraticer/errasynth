# Reading other synths' presets

ErraSynth imports preset files written by other instruments, so that a sound you
already have does not have to be rebuilt by hand. This note says exactly what is
read, how, and what is deliberately not done — it is the record we would point at
if anyone asked.

## What is read

| file | written by | reader |
|---|---|---|
| `.fxp` | Serum 1 (and any other VST2 preset host) | `Source/FxpImporter.h` |
| `.SerumPreset` | Serum 2 | `Source/Serum2Importer.h` |
| `.vital` | vital | the engine's own loader |

Dispatch is by **file content**, not by extension: the first bytes decide which
reader runs, and an unrecognised file is refused with a message rather than
guessed at.

## What the containers actually are

Both Serum formats are ordinary data containers, and both are readable with
standard libraries:

- **`.fxp`** is the VST2 preset chunk format — `'CcnK'` / `'FPCh'` opcodes, a
  zlib stream inside, a float32 parameter array at a fixed offset. The VST
  preset format is a published interface, not something private to one product.
- **`.SerumPreset`** is a 9-byte `"XferJson\0"` tag, a length-prefixed JSON
  metadata block (name, author, tags), then a `zstd` frame wrapping a CBOR
  document.

Neither payload is encrypted. The compression is a storage decision, not an
access control: anyone with a zstd or zlib library can decompress the bytes, and
`zstd` is already vendored under `Source/third_party/zstd/` for the engine's own
use.

## What this code does not do

1. **No Xfer code.** Not one line of Serum's source, binaries or assets is used,
   copied or linked. The readers are written against the bytes of preset files.
2. **No decryption and no circumvention.** There is no key, no licence check and
   no protection measure being bypassed, because the formats do not have one.
   Decompression is not decryption.
3. **No Serum in the product's identity.** The name, icon, site and marketing do
   not use "Serum"; the feature is described as importing preset files.
4. **No factory content is redistributed.** Presets are read from the user's own
   disk, converted in memory, and never written back into a Serum format.

## Provenance of the parameter tables

`Source/SerumTables.h` was transplanted from the parameter tables of the
**serum2vital** project (GPLv3, Ben Tesser) and has been maintained by hand here
since. That is a GPLv3-to-GPLv3 carry-over, consistent with this project's
licence, and the attribution stays in the file header.

## Trademark

ErraSynth is not affiliated with, endorsed by, or sponsored by Xfer Records.
"Serum" is a trademark of Xfer Records, used here only to say which files can be
imported.

## If the rights holder objects

The readers are deliberately isolated: `Source/Serum2*.h`, `Source/Fxp*.h`,
`Source/SerumTables.h` and `Source/ImportReport.h`, plus the two entry points
that call them. Removing the feature is a small, contained change — delete those
files and have the import path report "this format is not supported" — and it
does not touch the engine, the editor or any preset already saved as `.errasynth`
(those store engine state, not Serum data). If Xfer Records asks for that, it
happens.
