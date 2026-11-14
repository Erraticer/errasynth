---
name: write_a_chord_part
type: howto
scope: []
when: 要和弦走向、和声底、进行，或问"这个情绪配什么和弦" —— 一个位置同时起几个音
tools: pattern_get, pattern_set, pattern_load, pattern_clear, note_on, sound_off
version: 1
---

# a chord part - the floor everything else stands on

Several notes at one `start` are a chord: identity is (start, pitch), so three
entries sharing a step stay three, and a repeated pitch collapses to one. No
chord object to configure.

## One pattern is one layer

The roll sounds through one patch at once: chords plus a lead line mean one
instrument has to be both, and most cannot - a pluck turns to mud, a bass loses
its fundamental. Settle which layer this is; if one patch must carry both, break
the chord open (below).

## Degrees do jobs

- I / i - home: stable, nothing pulls, nothing is asked.
- ii - a step away, and it wants V: motion without drama.
- iii / III - soft, ambiguous; often stands in for I without saying so.
- IV / iv - the open door. Lifts in major; iv is the borrowed sad one in minor.
- V / v - the pull: everything resolves here. In minor a major V is what makes
  the progression sound finished rather than merely stopped.
- vi / VI - the relative minor: the same notes as I, the opposite mood, and the
  one chord that makes major poignant.
- vii / VII - an unfinished V in major; VII in minor is the flat seven, no pull,
  and what makes a minor loop heroic.

## Progressions by feeling

Four bars, one chord per bar unless said otherwise.

- **I - V - vi - IV** - bright, forward, the most-used four there are; safe to
  the point of generic, so a chorus rather than a verse.
- **vi - IV - I - V** - the same four entered from the sad one: wistful, then
  hopeful, and the mood is which chord comes first.
- **I - vi - IV - V** - fifties, doo-wop, nostalgic and a little naive.
- **ii - V - I** - the jazz cadence, with sevenths or it is a hymn. For warm and
  clever.
- **i - VI - III - VII** - minor, cinematic, heroic grief: what people mean by
  epic.
- **i - iv - i - V** - minor, patient, folk-shaped; the V keeps reopening it.
- **i - VII - VI - VII** - modal, driving, never resolves: tension that will not
  let go.
- **one chord, or two alternating** - hypnotic; the melody does the work, and it
  is the cheapest way to keep a loop open.

## Voicing, in a synth

- Root lowest, third above it, fifth optional: the third decides major or minor,
  the fifth only decides size.
- Keep a chord inside an octave - C3 to C4 is the body. Below C2 a third is mud,
  above C5 a fifth is thin; the low end is where chords go wrong.
- Voice from the common tone: hold the note two chords share, move the rest by
  step. That is the difference between a progression and four unrelated blocks.

## Writing it

`pattern_get` first; `pattern_set` replaces the roll. One note per tone, the same
`start`, the same `length`; an array is `[start, pitch, velocity, length]` in steps:

    C - Am - F - G, a bar each, the top voice held where it can be:
    [[0,48,.8,16],[0,52,.8,16],[0,55,.8,16],
     [16,48,.8,16],[16,52,.8,16],[16,57,.8,16],
     [32,48,.8,16],[32,53,.8,16],[32,57,.8,16],
     [48,47,.8,16],[48,50,.8,16],[48,55,.8,16]]

Read down the columns: the bottom holds C then walks to B, the middle holds E
then steps up, the top holds G then A. Nothing jumps.

A pad fills the bar; a stab wants a sixteenth and silence. Which is a question
about the patch - ask what has been made.

**Broken chord**, when one sound must carry harmony and movement: stagger the same
tones - root, fifth, third, fifth on eighths, or root-fifth-octave in sixteenths.
That makes harmony readable on a sound that cannot hold four notes.

## Check it

1. Lowest note of each chord - that line is the bass, and the bass is what they
   hear as the harmony.
2. Is the third in every chord? Without it a chord is neither major nor minor,
   which reads as a mistake rather than as ambiguity.
3. Do any notes stay put between two chords? If none do, the voicing is jumping
   rather than moving.
4. Twelve notes in four bars is a lot through a wide sound; if it sounds like too
   much reverb, count the notes first.
