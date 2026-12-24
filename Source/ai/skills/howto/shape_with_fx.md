---
name: shape_with_fx
type: howto
scope: []
when: 按乐句和音色用途选择动作与试听方法，规划波表、调制、宏和动态效果，排查失真后低频变薄
tools: list, get, readout, lfo_shape, mod_curve, mod_list, mod_destinations, mod_connect, mod_set, mod_disconnect, set, measure
version: 3
---

# What should move, and when?

Keep the original. Match pitches, accents, lengths, gaps and tempo on a
copy. Respect edit limits, dry requests and close matches. Static can win.

## Choose by musical role

Try the player's phrase first. For a pluck
with a pad tail, keep fast notes distinct and listen for bloom in the gaps.

- Sub: keep pitch and weight steady. Check short repeats and low holds.
- Riddim / Neuro: protect the bass pulse. Compare two hits and a hold.
  Try a vowel or grit on the answer. For Reese, check beating across notes.
- Lead: keep the melody clear. Compare detached and connected notes,
  then a held note with expression.
- Pluck / keys: vary touch before adding space. Check fast repeats and gaps.
- Chord / pad: preserve inner notes. Change chords under a ringing tail.
  For rhythmic chords check the pulse. For pads follow a slow swell.
- Acoustic: separate attack from body. Compare soft and hard repeats
  across pitches before adding variation.
- Percussion / one-shot FX: shape impact and decay. Check the next hit
  and the tail in context. A one-off may need no performance control.

## Time and routing

Per voice, use envelopes and voice filters. Global FX affect earlier
notes too. For a specific beat check overlaps and other notes at the
same velocity. A global macro affects both. Consider host automation.
Check LFO sync, retrigger and release. Short notes may miss an accent.
Check chorus, flanger and phaser built-in LFO rates, sync and depth.

Keep routing. DIRECT OUT skips the rack. Check which layers reach it.
Use `readout` on `effect_chain_order`. Check `effectChain.order`, `enabled`
and `bypassed` if present. Drag pedals in FX. Never write raw order codes.
Check switches, mix and base via `list` and `get`. See `load_skill` globals.

Inspect every shared source via `mod_list`, including bypassed links.
Keep intentional bypasses. Check `mod_destinations` before `mod_connect`.
Edit links via `mod_set`. Verify depth, target and bypass. On refusal
stop and inspect the matrix. Use `mod_curve` for one link (screen y=0 high).
For shared edits use `lfo_shape` get, preview and set (level 1 high).
See `load_skill` modulation.

## Test one move when the voice falls short

Delay repeats, reverb adds space, chorus thickens, flanger and phaser
sweep. Try compression for dynamics or frequency shifting for metal.

- Bite: short envelope to `distortion_drive`, or reuse the existing accent LFO
  without reshaping it. If raw bass holds but fades at matched loudness,
  try lowering base drive at the same depth before adding sub. Check
  the gaps as well as the peaks. Try reversing only the drive link
  within the same range for an answer. Check average tone again.
- Vowel: compare voice filtering or `osc_1_wave_frame` with moving
  `eq_band_cutoff` at useful gain or `phaser_center` after checking depth.
- Crowded plucks: lower delay mix first. If tails suffer, try a small
  negative unipolar envelope to `delay_dry_wet`. Check overlapping chords.
  New attacks can duck previous echoes.

For expression, try a free macro such as `macro_control_1` for FM depth
and drive, or use `mod_wheel` for live emphasis. Preserve mappings.
Check rest, middle and high on a copy, then restore the starting value.
Check bass, peaks and pulse. Try level compensation if louder masks
change. Keep intentional dynamics. Explain how to play it and flag
untested ranges. Wheel needs MIDI.

Check the part to preserve on a single note and a phrase.
Compare dry, a stronger static setting and motion. In measure with phrase,
use routeTrial with slot, source, destination and fromAmount from mod_list.
Try amount=0 for one link. Use patchTrial for linked knobs and depths.
Check raw peaks and bass before matching loudness by constant gain.
Test soft, low and high notes. Report measured trends.
Leave the listening decision to the player. If it masks the pulse or
adds little, reduce depth or remove the new link via `mod_disconnect`.
