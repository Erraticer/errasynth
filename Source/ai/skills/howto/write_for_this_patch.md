---
name: write_for_this_patch
type: howto
scope: [env_1_*, polyphony, portamento_*, sample_*]
when: 要在钢琴窗里给某个音色写音符之前 —— 先量这个音色允许写什么，再决定写成低音、节奏、琶音还是旋律
tools: get, preset, library_preset_read, pattern_get, pattern_set, note_on, note_chord, sound_off, measure
version: 1
---

# write for this patch, not for a genre

## Why you measure before you write

Guides written for instruments say "a trombone cannot leap fast". That is about
lips and breath. Here the same limit comes out of `env_1_attack`: at 1.2 seconds
the note has not arrived before the next one begins. The patch is the
instrument, and unlike a trombone it will tell you its numbers.

So `get` first. For envelope times, divide physical.ms by 1000 to read the table in seconds.

| read | says | what changes |
|---|---|---|
| `env_1_attack` | < 0.03 pluck, 0.03-0.12 normal, > 0.12 swell | at 120 BPM a sixteenth is 125 ms: above 0.12 the sixteenths never speak. Write eighths, quarters, or whole bars |
| `env_1_release` | > 0.5 the tails overlap | dense writing turns to mud; the other way round, long notes bleeding into each other *is* the sound |
| `polyphony` | 1 means mono | a chord collapses to whichever note started last - write one line |
| `portamento_time` | > 0 glides | overlapping notes slide instead of restacking: this is where a bass slide comes from, and why a chord smears |

Then two flags: `sample_on` with `sample_keytrack` both at 1 means pitch is
playback speed, so a melody retunes the sample. Stay near its root or treat it
as texture.

The patch also has a description. `preset` names what is loaded, and
`library_preset_read` that name returns the author's own `notes` - when they say
"slow swell, play it long", that is the four numbers above said in words.

## Polyphony is allowed. Two jobs are not.

A layer may hold chords, octave doublings, a stab and a walk at once: several
notes at one `start` stay several notes, because identity is (start, pitch).

What one pattern cannot hold is two jobs. A bass line and a chord bed through
the same patch means one instrument has to be low and wide at once, and most
patches are neither. Settle which layer this is, then write that layer as
richly as it wants. The register is the tells: below C3 one job, C3-C5 another,
above C5 a third.

## Rhythm is a decision, not a default

Straight sixteenths for four bars is the shape of someone who did not decide.

- Pick the pattern: one long note per bar, a dotted-eighth push, a sixteenth
  pickup at the end of the phrase, a hole exactly where the kick lands.
- `swing` is 0..1 of half a step applied to odd steps. 0 straight, around 0.3 a
  light push, 0.67 the triplet shuffle. Above 0.7 it stops being swing.
- Rests carry the groove. A bar with three notes in the right places beats a
  bar with sixteen.

## Route

| the patch reads as | write | page |
|---|---|---|
| low, sustained, mono or gliding | a bassline | `write_a_bassline` |
| short, clicky, noisy, transient | a beat | `write_a_beat` |
| bright, short, repeats without tiring | an arp | `write_an_arp` |
| slow attack, wide, long release | a chord bed | `make_a_pad`, `write_a_chord_part` |
| anything, when they want to hum it back | a melody | `write_a_melody` |
| a sound that just needs showing off | a riff | `write_a_riff` |

## Done when

You can say in one sentence what this layer does in the loop, and the note count
fits the attack you read. If it sounds busy, the first suspect is not the notes
- it is that you wrote sixteenths into a patch that takes a tenth of a second to
open.
