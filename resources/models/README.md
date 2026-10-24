# The transcribe engine's model file

One file, and it is gitignored rather than committed (`.gitignore`:
`resources/models/*.onnx`), so a fresh checkout does not have it and the build
copies it only when it is there. This README is written first so the file has a
declared provenance and a checksum to verify against, which is the order that
stops a model of unknown origin from being committed "just to make it run".

| File | Size | What it is | Licence |
|---|---|---|---|
| `basic_pitch.onnx` | 230,444 B | Spotify Basic Pitch, ICASSP 2022, the `nmp` graph | **Apache-2.0** (code *and* weights) |

## Where it comes from

Taken unmodified from `spotify/basic-pitch`, `basic_pitch/saved_models/icassp_2022/nmp.onnx`
(tf2onnx 1.15.1 export, opset 15). No conversion, no quantization, no layer
touched — if the checksum ever differs from the one below, the file was not taken
from there.

```
sha256  2c3c1d144bfa61ad236e92e169c13535c880469a12a047d4e73451f2c059a0ec
```

That value matches both the official repository and an independent redistribution
on Hugging Face (`Andremi/audioweb-models`, published as `analysis/basic_pitch_nmp.onnx`),
which is the check that makes "this is the real model" a measurement rather than
a claim.

## What it is, measured rather than read

```
input    [N, 43844, 1] float32      43844 = 22050 * 2 - 256, i.e. two seconds
output   [N, 172, 88]               note posteriorgram   (88 keys, A0 27.5 Hz up)
         [N, 172, 88]               onset posteriorgram
         [N, 172, 264]              contour, 3 bins per semitone
params   36,037                     ops: Conv x32, Pad x24, Slice x11, Reshape x67
speed    13.4 ms per 2-second window (CPU, ONNX Runtime 1.31, this machine)
```

The graph takes **raw audio** and does its own CQT internally, which is why there
is no feature extractor in `Source/Transcribe/` — the old pipeline needed CREPE
(85 MB) plus a hand-cut period; this one needs a 226 KB file and no front end.

Which output is which is **not** in the ONNX (they are named
`StatefulPartitionedCall:0/1/2`). Measured, and it is the opposite of the order
they are listed in: `:2` is the note posteriorgram, `:1` is onset, `:0` is the
contour. Getting this backwards produces exactly zero notes on real material, so
it is written down here instead of being rediscovered.

## If the model is missing

`Transcribe/TranscribePaths.cpp` searches, in order: `ERRA_SYNTH_MATCH_DIR`, the
binary's own `models/` folder, the VST3 bundle's `Contents/Resources/models/`,
and six levels up the tree looking for `resources/models/` (so a binary run
straight out of a build directory finds the repo copy). When none of them holds
the file, the TRANSCRIBE page says "engine unavailable" and nothing else
changes — every other tab keeps working.

The environment variable keeps its old `ERRA_SYNTH_MATCH_DIR` name because
verification harnesses and the capture skill set it; renaming it would break
them silently for the sake of tidiness.
