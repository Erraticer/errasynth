---
name: write_a_riff
type: howto
scope: []
when: 用户要一段示范乐句；或者音色已经立住、你问过并得到同意之后要写钢琴窗
tools: pattern_get, pattern_set, pattern_load, pattern_clear, pattern_export, note_on, sound_off
version: 1
---

# a riff - notes that show the sound off

## When this is the stage

Only when they asked for one, or when the sound is finished and they said yes to
your offer. The piano roll is their project: a riff nobody asked for is an edit
to somebody else's work. Offer first, write after - and say what the riff would
be ("a four-note hook on the offbeats"), because "want a riff?" is not an offer
anyone can answer.

This page is about the notes showing the patch off. If what they want is a line
they can hum back, that is `write_a_melody`; if they asked for a progression to
sit under something, that is `write_a_chord_part`.

And if you have not measured the patch yet, read `write_for_this_patch` first.
The envelope decides whether sixteenths exist for this sound at all, and a
bassline, a beat and an arp each have their own page there. Write for the patch
you loaded, not for the genre the preset name hints at.

## The sequence

1. **`pattern_get` first, always.** `pattern_set` replaces the roll - it does not
   add. Whatever is there now is gone unless you pass it back. `pattern_load`
   with the `data` string from `pattern_get` is the exact way back, since it does
   not round; `pattern_set` speaks in steps and is for new notes.
2. **Count in steps.** One step is a sixteenth: 24 ticks. 96 ticks is a quarter,
   so sixteen steps is one bar of 4/4 and a four-bar phrase is 64. `length` is
   how many steps the loop is.
3. **A note is `{start, pitch, velocity, length}`** - all of them in steps except
   `pitch`, which is a MIDI number (60 is middle C). `velocity` is 0..1.
4. **`swing` 0..1** delays the odd steps by up to half a step: 0 straight,
   about 0.3 a light push, 0.67 the triplet shuffle. Do not treat 0.5 as
   "neutral" - half of half a step is already a shuffle.
5. **`note_on` it before you call it done.** A line you have not heard is a
   guess, the same as a patch you have not heard.

## What goes wrong

- **Writing over their work.** The expensive one, and the only mistake here that
  destroys something. Read, keep, then write.
- **A riff that ignores the sound.** A sub bass and a bright pluck do not want the
  same line: the bass wants room between notes, the pluck wants to be heard
  alone. Write for this patch, not for a genre.
- **Sixteen notes on sixteen steps because the grid was open.** Rests are what
  makes a hook a hook.
- **`units` set to ticks with positions you counted in steps** - that is 24x off,
  and it will look like the tool is broken.

## Done when

It has one idea - a hook, a pulse on the offbeats, a rising figure - and the
sound is better for having it. When they want the notes in their DAW,
`pattern_export` writes one pass as a .mid in the synth's MIDI folder; that is
the hand-off, and it is worth naming.
