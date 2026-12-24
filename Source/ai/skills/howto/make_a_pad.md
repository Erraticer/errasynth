---
name: make_a_pad
type: howto
scope: []
when: 用户要"垫音""铺底""氛围""弦乐感"这类持续、缓慢、有厚度的音色，或者要一个"慢起"的和弦音色
tools: list, set, set_many, mod_connect, note_on, sound_off
version: 1
---

# 做一个 pad

A pad is **slow attack, unison width, and something moving inside it**. Reverb
is not what makes a pad; if the sound is static, no amount of reverb will fix
it.

Read the real ranges first, because every number below is meaningless without
them:

    list osc_1_      list filter_1_      list env_1_      list lfo_1_

## 1. Thickness

    set_many { osc_1_on: 1, osc_1_level: 0.7, osc_1_unison_voices: 7,
               osc_1_unison_detune: 2.5, osc_1_unison_blend: 0.6,
               osc_1_stereo_spread: 0.8 }

Then a second layer an octave down, quieter and narrower:

    set_many { osc_2_on: 1, osc_2_level: 0.45, osc_2_transpose: -12,
               osc_2_unison_voices: 3, osc_2_stereo_spread: 0.4 }

The `-12` is what gives the pad its body, and the level difference keeps it from
turning to mud. Two oscillators in unison at the same pitch is mud already.

## 2. Envelope

`env_1_*` is the amplitude envelope. Pass explicit seconds for its
times. Bare numbers use the fourth root of seconds.

    set_many {"values":{"env_1_attack":{"s":1.6},"env_1_decay":{"s":1.0},
                        "env_1_sustain":0.8,"env_1_release":{"s":1.8}}}

## 3. Tone

    set_many { filter_1_on: 1, filter_1_mix: 1.0, filter_1_cutoff: 62,
               filter_1_resonance: 0.15, filter_1_model: "Ladder" }

`filter_1_model` is an enum and is set by **label**, one of `Analog`, `Dirty`,
`Ladder`, `Digital`, `Diode`, `Formant`, `Comb`, `Phaser`.

`filter_1_cutoff` is in **semitones, 8..136 - not Hz**. 60 is around the middle
of the keyboard, so 62 is nearly open and a pad normally wants it lower.

The pads that sound expensive are the ones where the filter opens over time, so
do not stop here:

    mod_connect { source: "env_2", destination: "filter_1_cutoff", amount: 0.35 }
    set_many {"values":{"env_2_attack":{"s":2.0}}}

`env_2` is free - `env_1` is the amplitude envelope - and giving it a slower
attack than `env_1` is what makes the brightness arrive after the note does.

## 4. Movement

    set_many { lfo_1_frequency: -2.5, lfo_1_fade_time: 2.0 }
    mod_connect { source: "lfo_1", destination: "osc_1_wave_frame", amount: 0.2 }

`lfo_1_frequency` is exponential and runs -7..9, so -2.5 is a slow sweep rather
than a wobble. `lfo_1_fade_time` (seconds) brings the LFO in gradually, which is
most of what separates "alive" from "obviously modulated".

For drift rather than a cycle, use `random_1` instead of `lfo_1`.

## 5. Check it

    note_on { note: 48, velocity: 0.8 }

Hold it a few seconds, then `sound_off`. Two questions: does the top end arrive
after the note does, and does anything move while you hold? Thin - raise
`osc_2_level`. Static - raise the `lfo_1` amount, or move it to
`filter_1_cutoff` as well.

## What goes wrong

- `unknown control: filter_1_model` means the name was fine and the value was
  not: it is an enum, so pass `label`, not `value`.
- Loud on attack and then dull: the amplitude envelope is faster than the filter
  envelope. `env_1_attack` is too small, or `env_2_attack` too large.
- Everything reports `applied` and nothing sounds different: check `filter_1_on`,
  and check that the oscillator's `osc_1_destination` actually reaches the filter
  you are shaping.
