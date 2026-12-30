---
name: measure
type: howto
scope: []
when: 改完想确认到底动没动、想判断"更亮/更厚/更脏"是否真的发生了；也包括怀疑某个改动根本没生效
tools: measure, note_on, note_off, sound_off, get, readout
version: 2
---

# measure - check a specific change

Test predictions. Let the player judge the mix.

## Continuous performance

Use `measure` with `{"phrase":{"source":"project","tailSeconds":0.5}}` for
the internal roll with swing and CC1, or source `demo` for the preset.
Check performanceSource for ignored events.
Or supply phrase.notes (MIDI note, velocity 1..127, start, length), seconds
or beats, optional bpm and tailSeconds. Use keepReference=true on A, then
comparePhrase=referenceId on B with the same phrase. routeTrial tests one
depth without a reference. deltaLU measures level. Check sections and endPeak.

rawLevels shows pre-match sample peaks. overFullScale cannot prove clipping.
suggestedCutDb targets 2 dB headroom. Isolated renders skip DAW and user rack.
Check excludedUserModules and verify final levels in the host.

For linked changes use patchTrial. Add offerPatch=true for A/B review in AI.
Wait for the user. Never apply it yourself.

## Single note

Use note, seconds, velocity (defaults 60, 2, 0.8). Pick the intended register.
This briefly pauses audio. Allow at least 2 s for a more stable comparison.

## The numbers

- `rmsDb` / `peakDb` - compare level to the earlier patch.
- `crest` - peak over rms: high is plucky, low is sustained or squashed.
- `attackMs` - time to half of the loudest millisecond.
- `centroidHz` - spectral centre. Quote for brightness trends.
- `bandwidthHz` - how far energy spreads around that centre.
- `bandsDb` - eight bands, each as its share of the whole, in dB.
- `sideToMidDb` / `correlation` - width. A mono patch has no side at all.
- `zcr` - zero crossings per second: noise and high harmonics.
- `fingerprint` - numeric hash. Compare metrics for audible differences.
- `silent` - check first for bypassed oscillators or closed filters.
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
