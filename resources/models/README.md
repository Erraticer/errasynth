# The Syntheon engine's two model files

Both are loaded at conversion time by `Source/SynthMatch/` and both are copied
next to each format's binary by the build. They are **not** compiled in — see
`third_party/onnxruntime/README.md` for why an 85 MB model must not be mapped
into every plugin instance.

| File | Size | What it is | Licence |
|---|---|---|---|
| `crepe_model.onnx` | 85 MB | CREPE pitch tracker, the `full` capacity model, exported to ONNX | **MIT** (torchcrepeV2 / CREPE) |
| `wtsv2_tail.onnx` | 17 KB | The ADSR head of Syntheon's WTSv2, cut from the full checkpoint | **Apache-2.0** (Syntheon) |

## `crepe_model.onnx`

Taken unmodified from `torchcrepeV2/assets/crepe_model.onnx` (the package the
Syntheon inference code imports). CREPE itself is Kim et al., *"CREPE:
A Convolutional Representation for Pitch Estimation"* (ICASSP 2018); the MIT
licence travels with the torchcrepe implementation.

Input is a block of 1024 samples at 16 kHz, normalised per frame; output is a
360-bin pitch posterior over 32.70–2006.6 Hz at 20 cents per bin.
`Source/SynthMatch/PitchTrack.cpp` runs the Viterbi decode and the ±4-bin
weighted average over it.

## `wtsv2_tail.onnx`

**This one is derived, and the derivation is the point.** Syntheon's `WTSv2`
checkpoint is a 700 MB+ model whose `forward()` spends most of its cost building
a `signal` (harmonic + noise) so the *training* loss can compare audio. Nothing
downstream of `signal` flows back into what a `.vital` preset needs:

```
adsr       <- loudness  -> attack_gru / decay_gru / sustain_gru -> *_head
attention  <- wavetables-> attention_wt1 -> softmax
```

So the exported graph takes `loudness (1,400,1)` and `wavetables (1,1,512)` and
returns `attack`, `decay`, `sustain`, `attention`. Measured agreement with the
original PyTorch forward pass over the three reference materials:
**max absolute difference 1.1e-7**, i.e. float32 noise.

The export script and its reference dump live in the working notes
(`D:\synth-eval\export_onnx.py`), not in this repo — the model is what ships, and
re-deriving it needs the upstream checkpoint, which is not ours to redistribute.

Note that `wavetables` has **no effect** on the ADSR outputs: measured, feeding a
different wavetable moves attack/decay/sustain by exactly zero. It is still an
input because the graph's `attention` branch reads it, and `attention` is 1.0 for
a single-wavetable model regardless of its value (a one-element softmax).

## If a model is missing

`SynthMatch/SynthMatchPaths.cpp` searches, in order: `ERRA_SYNTH_MATCH_DIR`, the
binary's own `models/` folder, the VST3 bundle's `Contents/Resources/models/`,
and six levels up the tree looking for `resources/models/` (so a binary run
straight out of a build directory finds the repo copy). When none of them holds
both files, the MATCH page says "engine unavailable" and nothing else changes —
every other tab keeps working.
