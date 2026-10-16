---
name: route_build
type: howto
scope: []
when: 库里没有贴近的，要从零搭一个音色（第三条路）；也包括"从一个默认预制改成自己的"这种重建
tools: list, set, set_many, mod_connect, mod_disconnect, library_wavetables, library_wavetable_load, note_on, sound_off
version: 1
---

# build - the wavetable decides the rest

## When this is the route

The library holds nothing close, or they asked for a sound that could not have
been a preset. It is also where you arrive after the other two were tried and
did not fit - say the switch out loud, because "their pads were all too polite,
so I built this" is worth more to them than a silent change of plan.

## The sequence

1. **The wavetable first.** A table that does not fit is the usual reason a
   patch comes out generic: a bright saw-shaped table cannot be shaped into a
   hollow flute, and no filter work repairs a wrong source. `library_wavetables`
   to find one, `library_wavetable_load` to put it in.
2. The oscillator: pitch, level, unison. Thickness before tone.
3. The filter. `filter_1_cutoff` is in semitones, 8..136, and a pad does not
   want it high. The model is an enum and is set by label.
4. The envelopes, `env_1_*` first - that is the amplitude one. Times are
   seconds, and the whole envelope tops out near 2.4 s, so "slow" is 1.6.
5. Modulation, once the body holds: an LFO or a second envelope into the
   parameter that carries the movement. One or two links, placed on the control
   where the movement belongs.
6. Effects last, and as a decision rather than a default.

`make_a_pad` is this sequence worked through on one sound, with numbers. Read it
before your first pad.

## What goes wrong

- Thirty parameters set in one pass. A build is a few ideas, not a sweep. When
  the sound refuses to change, `list` the family and find out what you are wrong
  about instead of adding more.
- A patch that sounds finished and never moves. If nothing changes while the
  note is held, the sound is a still image.
- Keeping the default table because choosing one is work. That is where generic
  comes from.

## Done when

The sound has one thing to say - "a slow, hollow, wide pad that opens late" -
and you can name in one sentence what carries it: the table, a link, a filter
envelope. If you cannot, the patch is a collection of settings rather than a
sound.
