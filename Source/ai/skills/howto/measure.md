---
name: measure
type: howto
scope: []
when: 改完想确认到底动没动、想判断"更亮/更厚/更脏"是否真的发生了；也包括怀疑某个改动根本没生效
tools: measure, note_on, note_off, sound_off, get, readout
version: 2
---

# measure - check a specific change

Measure specific predictions. Only the player can judge preference in the mix.

## Continuous performance

For a phrase, use measure with phrase.notes (MIDI note, velocity 1..127,
start, length), units seconds or beats, optional bpm and tailSeconds.
Use keepReference=true on A. Repeat the phrase with comparePhrase set to
referenceId on B. Alternatively, use routeTrial with phrase to test one depth
in isolation, without a reference. deltaLU measures loudness alone. Check sections and endPeak
for tails. Isolated instrument only, excludes user rack.

For linked changes use patchTrial. Add offerPatch=true for A/B review in AI.
Wait for the user. Never apply it yourself.

## Single note

Use note, seconds, velocity (defaults 60, 2, 0.8). Pick the intended register.
This briefly pauses audio. Allow at least 2 s for a more stable comparison.

## The numbers

- `rmsDb` / `peakDb` - how loud. Compare with your earlier reading of the same
  patch, never with a fixed target.
- `crest` - peak over rms: high is plucky, low is sustained or squashed.
- `attackMs` - time to half of the loudest millisecond.
- `centroidHz` - centre of gravity of the spectrum. Brighter or darker as one
  number, and the one to quote.
- `bandwidthHz` - how far energy spreads around that centre.
- `bandsDb` - eight bands, each as its share of the whole, in dB.
- `sideToMidDb` / `correlation` - width. A mono patch has no side at all.
- `zcr` - zero crossings per second: noise and high harmonics.
- `fingerprint` - the numbers above, hashed. It answers "is this bit-identical",
  which is usually no even when nothing audible changed: compare the numbers.
- `silent` - read this first. A bypassed oscillator or a closed filter measures
  as nothing, and nothing is not a quiet patch.
- `settledMs` / `analysedMs` - the skipped start and the measured part, in ms.

## Reading bandsDb

Shares, not levels: eight bands of equal energy each read about -9 dB, and one
holding a third of the energy reads about -5 dB. Loudness is `rmsDb` and only
`rmsDb`; never compare a band against a level.

The edges run from 40 Hz to Nyquist in eight log steps of about 1.14 octaves; at
44.1 kHz they land near 40 / 88 / 194 / 427 / 939 / 2067 / 4551 / 10017 Hz. Band
0 is sub, bands 1 to 3 are body, band 5 is presence, band 7 is air. A band below
about -40 dB holds almost nothing and swings wildly for no audible reason -
ignore those rather than reporting them.

## How far a change has to move

Ten identical readings of one patch, 2 s each, on this machine:

| field | spread from doing nothing |
|---|---|
| `rmsDb`, `peakDb` | about 2 dB |
| `crest` | about 0.9 |
| `centroidHz` | under 1 percent |
| `bandwidthHz` | about 5 Hz |
| `bandsDb`, bands 3 to 7 | about 1.5 dB |
| `attackMs` | up to 25 ms - do not quote it precisely |

A change under 2 dB of level, under 1 percent of centroid, or under 2 dB in a band
is not a result - it is the engine. Quote the move only when it is bigger; when it
is smaller, say the reading did not settle rather than claiming a direction.

## Three habits

1. **Before and after.** One number says little; the same number from before the
   change says what the change did.
2. **One change between two readings.** Two changes and one reading cannot be
   told apart, and you will credit the wrong one.
3. **Same note, same length, both times.** Anything else is not a comparison.

## What goes wrong

- Believing `silent` when the oscillator is simply off. Check `osc_1_on`.
- Reading `centroidHz` as a pitch. A bright hiss and a bright saw can share one.
- Measuring an effect that is bypassed. Every module has an `_on` control.
- Measuring a two-second-attack pad over two seconds, so the reading describes
  the swell rather than the sound.

## Done when

You can state a change as numbers - "centroid 1840 to 1260 Hz, band 5 down 7 dB" -
and those moves are larger than the column above.
