---
name: refine
type: howto
scope: []
when: 用户说"太亮/太闷/太薄/太糊/太脏/太软/太干/太吵"这类词，要在这个已有音色上改，而不是重做
tools: measure, get, set, set_many, readout, list, note_on, note_off
version: 1
---

# refine - they gave you a word, not a parameter

## When

Most requests are not "build me a bass". They are "that bass is too bright". The
patch already exists and it is theirs - you are changing a few values inside
something they made, and a rebuild is a different request that throws their work
away. This page is for the word-shaped request.

## The loop, four steps, always in this order

1. `measure` first, at the note they play. Without the "before" number step 4 has
   nothing to compare with, and the change is unverifiable.
2. Find the one family that owns the word, in the table below.
3. `get` the control, then move it by a step you could hear - the "how far"
   column. One control, one direction.
4. `measure` again, and report the number that moved.

If the number did not move, the word was not about that family. Go back to step 2
rather than pushing the same control harder - the second push is how a patch ends
up somewhere nobody asked for.

## The words

| they say | usually true | move | how far | confirmed by |
|---|---|---|---|---|
| too bright, harsh, 刺 | energy above about 2 kHz | `filter_1_cutoff` down; if that loses the body, `eq_high_gain` down instead | 6 to 12 semitones (12 is an octave) or -3 to -6 dB | centroidHz down, bands 5-6 down |
| too dull, dark, 闷 | no top | `eq_high_gain` up | +3 to +6 dB | centroidHz up, bands 6-7 up |
| too thin, 单薄 | nothing below the fundamental | a second oscillator an octave down: `osc_2_on`, `osc_2_transpose` at -12, `osc_2_level` up; or `eq_low_gain` up | -12 semitones, +3 dB | bands 0-1 up, crest down |
| too muddy, 糊 | low mids crowding | `eq_low_gain` or `eq_band_gain` down, and `reverb_pre_low_cutoff` up if a reverb is on | -3 to -6 dB, +12 | bands 1-3 down |
| too dirty, 脏 | harmonics stacked on harmonics | `distortion_drive` down, or `distortion_mix` down | -6 dB, -0.2 | zcr down, bands 6-7 down |
| no punch, 软 | attack too slow, or the crest is squashed | `env_1_attack` down | to about 0.01 s, from anything above 0.05 | attackMs down, crest up |
| too quiet or too loud, 吵 | level, or a compressor that never engages | `volume` - a linear gain, not dB, so `list` it before guessing - or `compressor_low_upper_threshold` | steps of 20 percent, -6 dB | rmsDb |
| too dry, 干 | no space | `reverb_on`, then `reverb_dry_wet` up with `reverb_size` and `reverb_decay_time` set first | +0.15, +0.2 | sideToMidDb up, the tail lengthens |
| washed out, far, 远 | too much space | `reverb_dry_wet` down, `reverb_pre_high_cutoff` down | -0.15, -12 | crest up, bands 4-5 down |
| too narrow or too wide, 窄 | sides against mid | `reverb_stereo_width` runs 0..2, `chorus_spread` runs 0..1 | plus or minus 0.3 | sideToMidDb, correlation |
| too stiff, lifeless, 死 | nothing moves | chorus, or an LFO wired to the cutoff with `mod_connect` | depth about 0.4, slow rate | nothing - see below |

The last row is the honest exception: a fingerprint only compares between two
calls with the same note and length, so no single number says "this now moves".
Say it is a movement you cannot verify and let them be the judge.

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

You can name the control, the number it was, the number it is, and the
measurement that moved - in one sentence, before they have to ask.
