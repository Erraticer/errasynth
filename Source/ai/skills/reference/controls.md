---
name: controls
type: reference
scope: osc_1_*, osc_2_*, osc_3_*, sample_*, filter_1_*, filter_2_*, filter_fx_*, distortion_*, chorus_*, phaser_*, flanger_*, eq_*, compressor_*, delay_*, reverb_*, frequency_shifter_*, env_1_*, env_2_*, env_3_*, env_4_*, env_5_*, env_6_*, lfo_1_*, lfo_2_*, lfo_3_*, lfo_4_*, lfo_5_*, lfo_6_*, lfo_7_*, lfo_8_*, random_1_*, random_2_*, random_3_*, random_4_*, macro_control_*, portamento_*, modulation_1_*, modulation_64_*
when: 要写任何控制之前先看名字的形状 —— 哪些族带槽号、哪些是不带槽号的整名、枚举怎么写、哪些单位出乎意料
tools: list, get, set, set_many
version: 1
---

Every control has one of two shapes, and knowing which is which is the
difference between a name that works and `unknown control`.

## Slotted families

These are prefixes: the slot number is part of the name, and so is the
underscore in front of it.

    osc_1_ osc_2_ osc_3_        the oscillators
    sample_                     the sample player
    filter_1_ filter_2_         the two filters
    filter_fx_                  a filter model applied as an effect
    env_1_ .. env_6_            envelopes
    lfo_1_ .. lfo_8_            LFOs
    random_1_ .. random_4_      random generators
    modulation_1_ .. modulation_64_   the modulation matrix slots

    distortion_ chorus_ phaser_ flanger_ eq_ compressor_ delay_ reverb_
    frequency_shifter_

The ten effect families above are **not** slotted - there is one of each, so
`distortion_drive` is the whole name. Neither are the macros, and they are the
one place a slot number **ends** the name instead of introducing an underscore:

    macro_control_1 .. macro_control_4      not macro_control_1_

Everything else is a whole name too, `volume` and `bypass` included. `globals`
carries that list, and the controls whose units do not mean what they read like.

## The three habits

`list` first, with a prefix to narrow it - a bare `list` answers with every
control there is, in one reply. What comes back is the range, the units, the
current value and, for an enum, the labels.

A number must fit the range `list` reports. The engine clamps rather than
refusing, so an out-of-range write still reports `applied` and quietly becomes a
different sound. Read the control back when the exact value matters.

An enum is written as its **label**, never as its number - the exact string
`list` prints, spaces and capitals included. Matching ignores case but not
spelling: `Bit Crush` is a label and `bitcrush` is not a name.

## Units that surprise

    osc_1_level       0..1            a level, not dB
    filter_1_cutoff   8..136          semitones, not Hz
    env_1_attack      raw fourth root of seconds, read physical.ms
    lfo_1_frequency   raw log2(Hz), active only with lfo_1_sync=0
    volume            raw (80 + dB) squared, read physical.db
    filter_1_drive    dB
    osc_1_tune        -1..1           where 1 means 100 cents

Use set_many with {"dryRun":true,"values":{"env_1_attack":{"ms":3},
"filter_1_cutoff":{"hz":900},"volume":{"db":-6}}}. Review changes and errors.
Only a valid batch can be applied. Omit dryRun to apply. For a free-running
LFO use {"values":{"lfo_1_sync":0,"lfo_1_frequency":{"hz":2}}}.
For tempo sync read the sync and tempo labels instead.

Names are snake_case throughout. When `set` answers `unknown control`, stop
guessing and `list` a shorter prefix instead - the family on its own, osc_1_ or
distortion - then use the name that comes back rather than a second guess.
