---
name: write_a_bassline
type: howto
scope: []
when: 要低音、bass line、根音走向，或用户说"这个 loop 没有底" —— 一条在 C3 以下的线，给和声与鼓一个地面
tools: get, pattern_get, pattern_set, pattern_load, pattern_clear, note_on, note_chord, sound_off
version: 1
---

# a bassline - the note the loop stands on

## Where it lives

MIDI 28 to 55, that is E1 to G3. The fundamental wants to be under C3 (48).
Above C4 (60) it stops being a bass and becomes a low lead - a real difference,
because the ear stops reading it as the floor.

One low note at a time in the bottom octave. A second note up there is mud: two
pitches at 40 Hz beat against each other and neither is heard. Octave doubling
(root plus the same pitch twelve up) is the exception, and it is a sound, not a
harmony. A root-and-fifth stab is fine from C2 up.

## The skeleton, in four bars

1. **Root at step 0.** Not a fifth, not an anticipation - the first thing the
   loop does is state what key it is in.
2. **Land on the root again at the end**, so the last step walks back into the
   first. A loop that ends on the fifth sounds like it is waiting for something.
3. **Two chords carry four bars.** Walk the root to the next chord by a half
   step from below in the last one or two steps; that is the cheapest motion
   there is and it always works.
4. **The fifth and the octave are the movement.** Root, fifth, octave, back -
   three notes that describe one chord without ever stating it as a chord.

## Leave room for the kick

Where the kick is, the bass is not - unless the two are locked on purpose.

- Kick on 1 and 3: put the bass on the offbeats (steps 2, 6, 10, 14) and the bar
  breathes.
- Kick on every quarter: the bass wants a dotted-eighth push, so it lands just
  after the kick instead of on it.
- If you cannot hear where the kick is because there is none, ask. A bassline
  written blind against an unknown kick is a guess about the low end.

## Rhythm: one figure, then one change

Four bars of even quarters is not a bassline, it is a metronome with pitch.
Write one figure and vary it once:

- bar 1 roots on the downbeat; bar 2 the same figure pushed a sixteenth late;
- bar 3 drops to one long note and a rest - the hole is the tension;
- bar 4 walks up to the loop point.

Note `length` in steps: about 0.6 to 0.9 of the gap for a normal note, 0.4 for a
stab, and a whole bar when you want it to sit and hum. A bass note that rings
past the next one is a different instrument.

## If it is mono, or glides

`polyphony` 1 with `portamento_time` above 0: overlap the two notes by one step
and the pitch slides. That slide is the only ornament this patch has, so use it
on the move to a new chord, once per phrase - twice and it is a gimmick. And no
chords here at all: the second note cancels the first.

## Two things worth doing before you say it is done

- `note_on` the lowest note alone. If it does not sound like the key, the line
  is decorative.
- Check what the bass does at the loop point: it should be on the root, or one
  step away from it.

## Done when

The low line can be hummed on its own, it returns home at the loop, and there is
at least one place in four bars where it says nothing.
