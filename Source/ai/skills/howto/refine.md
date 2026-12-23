---
name: refine
type: howto
scope: []
when: 用户说"太亮/太闷/太薄/太糊/太脏/太软/太干/太吵"这类词，要在这个已有音色上改，而不是重做
tools: measure, get, set, set_many, readout, list, note_on, note_off
version: 2
---

# refine - they gave you a word, not a parameter

## When

For diagnosis only, stay read-only. Respect the edit boundary. Preserve
other targets of shared sources. For a specific moment or a bass that
thinned after FX, `load_skill` shape_with_fx before using the table.
Compare that moment and what should stay steady in the actual phrase.

## For a single symptom

1. Identify what to listen for and preserve the original setting. If a
   single note can test the change, `measure` a baseline when playback is idle.
2. Treat the table as hypotheses. Check the active path and musical role.
3. `get` the control, then move it by a step you could hear - the "how far"
   column. One control, one direction.
4. Repeat any baseline measurement under the same conditions. Offer an A/B
   on the same phrase and point out the moment to compare.

If the number did not move, check the signal path and whether the measurement
captures the symptom before making another change.

## The words

| they say | usually true | move | how far | confirmed by |
|---|---|---|---|---|
| too bright, harsh, 刺 | energy above about 2 kHz | `filter_1_cutoff` down; if that loses the body, `eq_high_gain` down instead | 6 to 12 semitones (12 is an octave) or -3 to -6 dB | centroidHz down, bands 5-6 down |
| too dull, dark, 闷 | no top | `eq_high_gain` up | +3 to +6 dB | centroidHz up, bands 6-7 up |
| too thin, 单薄 | weak body or louder highs | compare raw bass and matched loudness first. If drive masks the body, try less drive. Only boost `eq_low_gain` for a real deficit in its band | small steps | bass vs level and peaks |
| too muddy, 糊 | low mids crowding | `eq_low_gain` or `eq_band_gain` down, and `reverb_pre_low_cutoff` up if a reverb is on | -3 to -6 dB, +12 | bands 1-3 down |
| too dirty, 脏 | harmonics stacked on harmonics | `distortion_drive` down, or `distortion_mix` down | -6 dB, -0.2 | zcr down, bands 6-7 down |
| no punch, 软 | attack too slow, or the crest is squashed | `env_1_attack` down | to about 0.01 s, from anything above 0.05 | attackMs down, crest up |
| too quiet or too loud, 吵 | level, or a compressor that never engages | `volume` - a linear gain, not dB, so `list` it before guessing - or `compressor_low_upper_threshold` | steps of 20 percent, -6 dB | rmsDb |
| too dry, 干 | no space | `reverb_on`, then `reverb_dry_wet` up with `reverb_size` and `reverb_decay_time` set first | +0.15, +0.2 | sideToMidDb up, the tail lengthens |
| washed out, far, 远 | too much space | `reverb_dry_wet` down, `reverb_pre_high_cutoff` down | -0.15, -12 | crest up, bands 4-5 down |
| too narrow or too wide, 窄 | sides against mid | `reverb_stereo_width` runs 0..2, `chorus_spread` runs 0..1 | plus or minus 0.3 | sideToMidDb, correlation |
| too stiff, lifeless, 死 | check existing motion | `load_skill` shape_with_fx | compare one change | ask the player |

One measurement cannot establish how a phrase moves. Ask for a listening check.

## Two things the table cannot say

- **The word may be about the mix, not the patch.** "Too bright" on a pad under a
  vocal often means "needs less space" - a filter and a level, not an EQ curve.
- **Sometimes the honest answer is a rebuild.** If four controls have moved and
  the word is still there, say so and offer to start again.

## What goes wrong

- Moving two controls then measuring once: you learn nothing about which worked,
  and you will credit the wrong one.
- Reporting success without measuring. They hear it; a false claim costs more
  than an admitted guess.
- Raising an effect's mix while its `_on` control is still 0.
- Cutting the cutoff until the body disappears, then adding gain to compensate.

## Done when

Give the player the original and new values, one listening cue, and any
measured trend. Let them decide which version fits.
