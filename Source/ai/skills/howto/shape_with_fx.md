---
name: shape_with_fx
type: howto
scope: []
when: 主体立住之后判断要不要挂效果、选哪一个；也包括声音始终不像、要找出来缺的是哪一段
tools: list, get, set, set_many, readout, mod_connect, note_on, note_off, measure, sound_off
version: 1
---

# shaping - the body is not the sound

## When this is the stage

Every route ends here, and it is a decision rather than a default. A dry
oscillator through a filter can be correct and still sound like nobody played it.
What separates a patch from a record is almost always what happens after the
voice.

Ask which one of three things is missing, because the answer names the effect:

- **frequency** - dull, or thin. A filter or an EQ job.
- **time** - it arrives and leaves too fast, or it never stops. A delay.
- **space** - it sounds like a small dry box. A reverb.

## The nine, grouped as the panel groups them

Nine effects, plus filter FX. The groups below are the ones on the panel, so you
and the user end up naming the same knobs. Every one of them carries an `_on`
control, and a bypassed effect explains a lot of silence - check it before you
wonder why nothing changed.

**Space - the reverb.** `reverb_size` and `reverb_decay_time` set the room.
`reverb_pre_low_cutoff`, `reverb_pre_high_cutoff` and the two shelves keep the
tail out of the low end. `reverb_stereo_width` is the last thing you touch. Note
that `reverb_chorus_amount` lives inside the reverb; it is not the chorus effect.

**Time - the delay.** `delay_sync` and `delay_tempo` put the repeats on the grid
and `delay_feedback` decides how many survive. `delay_filter_cutoff`,
`delay_filter_spread` and `delay_damping` make each pass darker, which is what
keeps a long delay from smearing the mix.

**Movement - chorus, flanger, phaser.** All three read rate then shape. The
chorus thickens and de-tunes and is the polite one. The flanger is the metallic
sweep. The phaser is the same idea without the comb, darker and wider. They
answer one question between them: pick one.

**Weight and grip - distortion, compressor.** In the distortion,
`distortion_type` first (it is the label list), then `distortion_drive`; its
filter group is a real filter, so drive and filter are one move rather than two.
The compressor is three bands with the same five controls each - threshold,
ratio and gain per band - and it is how a patch gets loud without getting sharp.

**Pitch and tone - frequency shifter, EQ, filter FX.** The frequency shifter
moves pitch in Hz rather than by ratio, which is what breaks the harmonic
relationship and turns a sound metallic or bell-like. The EQ is low, band and
high, each with mode, cutoff, resonance and gain. Filter FX is a filter model
used as an effect; it is not `filter_1_cutoff` and it does not replace the voice
filter.

## The order the rack sits in

`effect_chain_order` is a single number encoding a permutation of all ten
effects - a Lehmer code, 0..3628799, not a position. **Never write it.** You
cannot work out the code for "reverb after delay" by hand, and any number you
guess reshuffles the whole rack arbitrarily, which is worse than leaving it
alone. If they ask about the order, say the rack's order is fixed and that you
are choosing effects that work in it.

## What goes wrong

- **Reverb as the way to finish.** Put on everything, it flattens a patch into
  the same room as the rest of the track.
- **Two answers to one question** - a flanger and a phaser together, a delay and
  a reverb both covering the tail.
- **Setting `dry_wet` and nothing else.** Every effect has a mix control; the mix
  is not the decision, the character is.
- **Reaching for `reverb_chorus_amount` when you meant the chorus effect.** They
  live in different families.

## Done when

You can say what each effect is doing in the same sentence as why - "a short room
so the pluck has somewhere to land", not "added reverb". Turn each one on at a
real mix value, then `measure` - a chain you have not measured is a guess, and
`note_on` alone only tells you the user can hear it, not what they hear.
