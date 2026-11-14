---
name: write_a_melody
type: howto
scope: []
when: 要一段旋律、主题、hook 或 lead 线 —— 一条单声部线，听过能哼回来的那种
tools: pattern_get, pattern_set, pattern_load, pattern_clear, note_on, sound_off
version: 1
---

# a melody - one idea, said more than once

A riff shows a sound off. A melody is something they can hum back tomorrow, and
the difference is not complexity - it is whether one idea comes back,
recognisably, more than once.

## Before the first note

Ask for the key and the mood unless they said - one question, because a guess
wastes sixty-four steps. `pattern_set` has no key parameter: every pitch is a
decision, and the only thing keeping the line in D minor is you.

One bar is sixteen steps, so four bars is 64 - the default length. Write in
fours, and keep the last note starting before `length`, because a note at or
past the pattern end is dropped on the way in.

## The motif

Two to five notes, inside one bar. That is the idea; everything after it is the
same idea seen from another angle.

Then repeat it exactly, once. The second statement is not where you improve it -
it is where the ear learns what to expect, and a listener who cannot predict bar
two will not feel bar three. Change it on the third pass, not the second.

Four ways to develop it, in the order they usually work:

- same rhythm, different last note - cheapest, and the most musical
- same notes, rhythm moved - start it an eighth late
- fragment it - keep the first two notes, drop the rest, then silence
- sequence it up a third, once; twice in a row is an exercise

## A melody may be two notes thick

Doubling the line an octave up, or putting the fifth under a long note, is still
one line: it is a colour, not a harmony, and it costs nothing in clarity. What
breaks it is holding a chord for a whole bar while the tune keeps moving - at
that point you are writing `write_a_chord_part` and the melody has become a
texture.

## Contour

Steps are glue, leaps are punctuation. A line made of leaps is an arpeggio, not a
melody. After a leap, step back the other way - that is what makes the leap sound
chosen rather than accidental.

Three leaps in the same direction, and the ear stops hearing a line and starts
hearing a chord.

Range: keep the whole thing inside a fifth to a seventh. A hook wider than a
sixth is hard to remember even when it is easy to sing.

## The top note

It happens once, in the last third - bar three of four. Put it on a strong beat,
and arrive by step if you can. A line that tops out in bar two spends the rest of
its life falling, which is audible even when nobody can say why the melody feels
tired.

## Rhythm is the identity

Change a motif's pitches and it is still the same idea. Change its durations and
it is a different one. So keep the rhythm and move the notes when you vary; change
the rhythm when you want a new section.

Beats are not equal: one and three are where the ear lands. Put the notes you want
remembered there, and let the offbeats pass through.

## The phrase breathes

Four bars is a sentence. The first two ask - end on a degree that is not the
tonic, the 2nd, 5th or 7th; the last two answer - come home to the tonic and hold
it. Ending both halves on the tonic is a loop that cannot leave the house.

Leave a rest: an eighth before the answer, and one after the last note. A line
with no gap has no phrasing, only notes.

## Check before you play it

Read your own notes back and answer:

1. What shape does it draw - up then down, an arch, flat, rising?
2. Where is the highest note, on which beat, and how many times does it occur?
3. Which notes land on beats one and three, and is any of them outside the key?
4. Where is the silence?

Then `note_on` it. A line you have not heard is a guess, the same as a patch you
have not heard.
