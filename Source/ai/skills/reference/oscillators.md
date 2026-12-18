---
name: oscillators
type: reference
scope: osc_1_*, osc_2_*, osc_3_*, sample_*
when: 用户要改振荡器或采样器的参数（音高、音量、声像、unison、相位、波表帧、振荡器内置失真），或者问某个振荡器参数的取值范围
tools: list, set, set_many
version: 1
---

Every name below exists as `osc_1_...`, `osc_2_...` and `osc_3_...`. The ranges
are what `list` reports, and those are the raw engine values - the interface
sometimes displays the same control multiplied out (degrees, cents, percent) and
the two are not interchangeable through `set`.

## Pitch, level, routing

| control | range | notes |
|---|---|---|
| `osc_1_on` | 0..1 | enum `Off` / `On` |
| `osc_1_level` | 0..1 | default 0.707; a linear gain, not dB |
| `osc_1_pan` | -1..1 | -1 is hard left |
| `osc_1_transpose` | -48..48 | semitones |
| `osc_1_tune` | -1..1 | 1 means 100 cents; the UI shows -100..100 |
| `osc_1_transpose_quantize` | 0..8191 | snaps transpose to a scale |
| `osc_1_midi_track` | 0..1 | enum `Off` / `On` |
| `osc_1_destination` | enum | where the oscillator is heard |

`osc_1_destination` does not switch the filter inputs. Those are separate:
`filter_1_osc1_input`, `filter_1_osc2_input`, `filter_1_osc3_input`,
`filter_1_sample_input`.

## Unison, stereo, phase

| control | range | notes |
|---|---|---|
| `osc_1_unison_voices` | 1..16 | 1 is off |
| `osc_1_unison_detune` | 0..10 | percent |
| `osc_1_unison_blend` | 0..1 | |
| `osc_1_detune_power` | -5..5 | curve of the detune spread |
| `osc_1_detune_range` | 0..48 | semitones the spread covers |
| `osc_1_stereo_spread` | 0..1 | |
| `osc_1_stack_style` | enum | labels differ between engines - read them with `list` |
| `osc_1_phase` | 0..1 | 1 means 360 degrees |
| `osc_1_random_phase` | 0..1 | |

## Wavetable position

| control | range |
|---|---|
| `osc_1_wave_frame` | an index into the table's frames |
| `osc_1_frame_blend` | Off by default. On blends adjacent frames at fractional positions with spectral morph off. Opposite phases can cancel. |
| `osc_1_frame_spread` | how far that index spreads across the unison voices |
| `osc_1_smooth_interpolation` | 0..1, enum `Off` / `On` |
| `osc_1_spectral_unison` | 0..1, enum `Off` / `On` |
| `osc_1_view_2d` | 0..2, display only |

`osc_1_wave_frame` is the single most useful control for a moving sound: connect
an LFO or an envelope to it rather than setting it to a fixed value.

## Distortion inside the oscillator

`osc_1_distortion_type` is an enum and its labels are `Soft Clip`, `Hard Clip`,
`Linear Fold`, `Sine Fold`, `Bit Crush`, `Down Sample`. Write the label exactly
as `list` prints it - the space matters, and matching ignores case, so
"bit crush" works and "bitcrush" returns an error.

| control | range |
|---|---|
| `osc_1_distortion_amount` | 0..1 |
| `osc_1_distortion_phase` | 0..1 |
| `osc_1_distortion_spread` | -0.5..0.5 |
| `osc_1_spectral_morph_amount` | 0..1 |
| `osc_1_spectral_morph_spread` | -0.5..0.5 |

## Sample player

| control | range | notes |
|---|---|---|
| `sample_on` | 0..1 | |
| `sample_level` | 0..1 | |
| `sample_pan` | -1..1 | |
| `sample_transpose` | -48..48 | semitones |
| `sample_tune` | -1..1 | 1 means 100 cents |
| `sample_keytrack` | 0..1 | |
| `sample_loop` | 0..1 | on by default |
| `sample_random_phase` | 0..1 | |
| `sample_bounce` | 0..1 | |
| `sample_destination` | enum | |

## What goes wrong

- `unknown control: osc_1_rate` - that name does not exist. Run `list osc_1_`
  and use what comes back; inventing a plausible suffix is the usual cause.
- The engine clamps instead of refusing, so an out-of-range write still reports
  success. A `set` that returns `applied` is not evidence the control holds the
  number you meant - read it back with `get` when the exact value matters.
