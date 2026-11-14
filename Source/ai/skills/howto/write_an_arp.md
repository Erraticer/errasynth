---
name: write_an_arp
type: howto
scope: []
when: 要把和弦铺成一条流动的音型、做 sequence / arp / pluck 律动，或用户说"让它动起来"
tools: get, pattern_get, pattern_set, pattern_load, pattern_clear, note_on, note_chord, sound_off
version: 1
---

# an arp - four notes, said in order

## The idea

An arpeggio is not a chord played slowly. It is a *rhythm* that happens to carry
the chord, and that is why the same four pitches at eighths and at sixteenths
are two different parts.

So pick the rate first. Sixteenths drive, eighths breathe, and a bar of eighths
with one sixteenth run at the end is a phrase. Set `length` per note to about
0.7 to 0.9 of the step: shorter is a pluck, exactly 1.0 and the notes butt into
each other with no attack left.

## The shape

Pick four to six pitches and cycle them. The order is the character:

- **up** - 1 2 3 4. Neutral, forward, the default.
- **down** - 4 3 2 1. Darker at the same notes; use it when the sound is bright.
- **up-down** - 1 2 3 4 3 2. Rolls, and never quite lands - good for a bar that
  should not feel finished.
- **broken** - 1 3 2 4. Skips, which reads as movement without more notes.
- **pedal** - the top note repeated between the others. This is what makes an
  arp sound like a sequence and not a scale.

Range: two octaves at most. Above that it stops being one gesture. The top note
is the one the ear follows, so it is the one that should be the chord's colour -
the third or the seventh, not the root every time.

## Two notes at once is allowed, and useful

An arp does not have to be single notes. Root plus fifth at every step gives a
wide sequence; root plus octave gives weight; a three-note stack on the first
step of each bar, single notes after, gives a phrase an accent without velocity
(which this engine may not route - if `mod_list` shows nothing reading velocity,
it will not carry one).

Past three simultaneous notes it is a chord stab with a delay, not an arp.

## Variation without new notes

Sixty-four decisions is not music. Four pitches cycling, varied three ways:

- **accent** every fourth step - by length, or by pitch if velocity is not wired;
- **direction** changes once, in bar 3, and stays changed;
- **a hole** - drop one step in the last bar, and the loop point lands harder
  for it.

`swing` 0.2 on sixteenths is a lazy arp; 0.5 is a shuffle and wants hats to
agree with it.

## Watch the release

If `env_1_release` is above 0.5, a sixteenth arp is a wash and the notes are not
meant to be separated - let them overlap, that is the shimmer. If you want
definition instead, shorten the notes; the patch will not do it for you.

## Done when

It reads as one line rather than sixty-four decisions, the pitch set is four to
six notes, and the thing changes exactly once.
