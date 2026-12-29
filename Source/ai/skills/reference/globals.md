---
name: globals
type: reference
scope: volume, bypass, polyphony, legato, oversampling, velocity_track, beats_per_minute, effect_chain_order, view_spectrogram, pitch_bend_range, pitch_wheel, mod_wheel, mpe_enabled, stereo_*, voice_*, portamento_*, macro_control_*, distortion_*, chorus_*, phaser_*, flanger_*, eq_*, compressor_*, delay_*, reverb_*, frequency_shifter_*, filter_fx_*
when: 用户要改一个没有槽号的控制 —— 总音量、复音数、滑音、弯音范围、声部优先级、立体声模式、效果器链顺序，或者某个效果器模块内部（distortion / chorus / phaser / flanger / eq / compressor / delay / reverb / frequency_shifter / filter_fx）的参数
tools: list, set, get, readout
version: 1
---

Use `list` to check exact names such as `volume` and `bypass`.
Controls without a range below use 0..1.

## Level, voicing, performance

`volume` 0..7399.4404 - raw (80 + dB) squared. Read physical.db and write
via set_many with {"values":{"volume":{"db":-6}}}. `bypass`, `polyphony` 1..32, `legato`, `oversampling` 0..3,
`velocity_track` -1..1, `pitch_bend_range` 0..48, `pitch_wheel` -1..1,
`mod_wheel`, `mpe_enabled`, `beats_per_minute` 0.3333333..5 - beats per second
(BPM/60: 80 = 4/3, 120 = 2). Host tempo wins. Standalone analysis, grid,
wave auditions and export use this value. Pattern keeps its own clock (120 BPM default).
Oversampling is a quality setting. Avoid changing it as part of routine patch
design. A new request may remain pending until the next audio restart or
project reload. The selected index alone cannot confirm the running rate.
Use `readout` on `effect_chain_order` to inspect `effectChain.order` when
available. Drag pedals in the FX panel to reorder. Never write the raw code.
`view_spectrogram` 0..2 - a display setting; changing it moves no audio.

`voice_amplitude`, `voice_override`, `voice_priority` 0..4, `voice_transpose`
-48..48, `voice_tune` -1..1 - the five voice settings. `stereo_mode`,
`stereo_routing`, then the portamento_ family: `portamento_force`,
`portamento_scale`, `portamento_slope` -8..8, `portamento_time` -10..4. The
four macros are globals too: `macro_control_1` .. `macro_control_4`.

## Effects

Ten effect modules, each its own family prefix and listable that way. They are
written here with the prefix factored out - drive under distortion_ is
distortion_drive - so the page fits its budget. Every module has an `on`
control, and `on` at 0 is the usual reason an effect seems to do nothing.

distortion_  drive -30..30, filter_blend 0..2, filter_cutoff 8..136,
  filter_order 0..2, filter_resonance, mix, on, type 0..5

chorus_  cutoff 8..136, delay_1 -10..-5.64386, delay_2 -10..-5.64386, dry_wet,
  feedback -0.95..0.95, frequency -6..3, mod_depth, on, spread, sync 0..3,
  tempo 0..10, voices 1..4

phaser_  blend 0..2, center 8..136, dry_wet, feedback, frequency -5..2,
  mod_depth 0..48, on, phase_offset, sync 0..3, tempo 0..10

flanger_  center 8..136, dry_wet 0..0.5, feedback -1..1, frequency -5..2,
  mod_depth, on, phase_offset, sync 0..3, tempo 0..10

eq_  band_cutoff 8..136, band_gain -15..15, band_mode, band_resonance,
  high_cutoff 8..136, high_gain -15..15, high_mode, high_resonance,
  low_cutoff 8..136, low_gain -15..15, low_mode, low_resonance, on

compressor_  attack, band_gain -30..30, band_lower_ratio -1..1,
  band_lower_threshold -80..0, band_upper_ratio, band_upper_threshold -80..0,
  enabled_bands 0..3, high_gain -30..30, high_lower_ratio -1..1,
  high_lower_threshold -80..0, high_upper_ratio, high_upper_threshold -80..0,
  low_gain -30..30, low_lower_ratio -1..1, low_lower_threshold -80..0,
  low_upper_ratio, low_upper_threshold -80..0, mix, on, release

delay_  aux_frequency -2..9, aux_sync 0..3, aux_tempo 4..12, damping, dry_wet,
  feedback -1..1, filter_cutoff 8..136, filter_spread, frequency -2..9, on,
  style 0..3, sync 0..3, tempo 4..12

reverb_  chorus_amount, chorus_frequency -8..3, decay_time -6..6, delay 0..0.3,
  dry_wet, high_shelf_cutoff 0..128, high_shelf_gain -6..0, low_shelf_cutoff
  0..128, low_shelf_gain -6..0, on, pre_high_cutoff 0..128, pre_low_cutoff
  0..128, size, stereo_width 0..2

frequency_shifter_  blur, delay 0..2, delay_balance, direction, dry_wet,
  feedback, level, mono_input, on, range -3.32193..14.2877, shift -1..1, width

filter_fx_  blend 0..2, blend_transpose 0..84, cutoff 8..136, drive 0..20,
  formant_resonance 0.3..1, formant_spread -1..1, formant_transpose -12..12,
  formant_x, formant_y, keytrack -1..1, mix, model 0..7, on, resonance,
  style 0..9

## What goes wrong

- unknown control: master_volume - you guessed a prefix the engine does not
  have. List the bare name, or the family prefix, and use what comes back.
- `set` clamps instead of refusing, so an out-of-range write still reports
  `applied`. Read the name back when the exact value matters.
