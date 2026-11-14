---
name: write_a_beat
type: howto
scope: [velocity_track]
when: 要鼓、打击乐、节奏型、groove，或用户说"给我一个 beat" —— 一条打击乐层的写法
tools: get, preset_read, pattern_get, pattern_set, pattern_load, pattern_clear, note_on, note_chord, sound_off, measure
version: 1
---

# a beat - where the bar starts, and where it breathes

## The grid

One step is a sixteenth, sixteen steps to a bar of 4/4, sixty-four to four
bars. Everything below is counted in steps: kick on 0 and 8, snare on 4 and 12,
hats wherever you put them.

## Four roles, and one patch may be all four

- **low** - the thump. On 0, and on 8 if the loop should push.
- **mid** - the crack. On 4 and 12; on 8 alone if it is half-time, which halves
  the perceived tempo without changing it.
- **high** - the tick. Eighths (every 2 steps) for space, sixteenths for drive.
- **the hole** - a step with nothing on it. This is a role too, and the one most
  often left unfilled.

Several notes at one `start` is normal and correct here: a kick and a hat on the
same step are a chord, and the ear hears one event with two parts. Use
`note_chord` when auditioning so you hear the stack, not a roll call.

If `sample_on` is 1 and pitch changes the *character* of the hit, the patch is a
sliced kit: pitch picks the piece. If pitch only retunes one hit, keep one pitch
and get variety from where the notes are, not from what they are.

## Velocity is not a volume here

This engine treats `velocity` as a modulation source. If the patch does not
route it, every hit lands at the same level and your 1.0 against 0.4 is
inaudible - the accents you wrote exist only in the file.

Check `mod_list` before you lean on it. If nothing reads velocity, get the
accent from the three things that always work:

- **length** - 0.4 step is tight, 1.0 is open, 2.0 is a hat with a tail;
- **pitch** - a closed and an open hat are two pieces on a kit, or two pitches
  on a sample;
- **placement** - the same hit one step late is a different accent.

Write velocity anyway (0.9 accent, 0.65 plain, 0.35 ghost) because the .mid
export and their DAW both read it - just do not depend on it in the synth.

## Groove

`swing` 0..1 delays the odd steps by up to half a step: 0 straight, 0.3 a light
push, 0.67 the triplet shuffle. Sixteenth hats with swing 0.5 are already a
shuffle - check it by playing it, not by trusting the number.

Ghost notes are what separate a drum machine from a drummer: one hit at 0.35
between two at 0.9, on a step you would not otherwise use.

## Four bars, not one

A bar is a loop; four bars is a phrase.

- Bar 1 states the figure, bar 2 repeats it - repetition is what makes it a
  groove rather than a pattern.
- Bar 3 drops one element (the hat off the last step, or the kick off 8).
- Bar 4 fills: two extra hits at the end, one step apart, and then the loop
  point arrives with intent.

## Done when

Someone can find beat one without counting, and there is at least one empty step
in every bar. Sixty-four hats in four bars is the ceiling, not a target.
