---
name: shape_with_fx
type: howto
scope: []
when: 设计可演奏音色、复刻或探索，安排波表、动态效果与宏，处理密集音符和尾音
tools: list, get, readout, lfo_shape, mod_curve, mod_list, mod_destinations, mod_connect, mod_set, mod_disconnect, set, measure
version: 1
---

# What should move, and when?

Keep the original. On a copy, match pitches, accents, note lengths, gaps
and tempo. Dry can be final. Preserve a close match or a requested dry tone.

## Choose the time scale

- **Per voice.** Envelopes and voice filters follow individual notes.
  A global effect can change earlier notes still ringing.
- **Held note.** Check existing movement. Chorus, flanger and phaser have
  built-in LFOs. Check rate, sync and depth even with an empty matrix.
- **Specific beat.** Check overlaps and other notes at the same velocity.
  A global macro affects them too. Precise timing may need host automation.

## Design the gesture

For contrast within a note, test one FX move if the voice alone falls short.
Identify what must stay steady. Check which layers feed the effect. DIRECT
OUT bypasses the rack. Preserve existing routing.

For a new gesture, inspect every destination first. Use `lfo_shape` get,
preview and set for a shared source (level 1 high). Use `mod_curve` for a
single link (screen y=0 high). `load_skill` modulation for examples.

Check LFO sync, retrigger and release. Compare short and held notes. If
the note dies or retriggers before an accent, more depth may do nothing.
Keep the static version when it already meets the brief.

- For bite on attack, use a short envelope into `distortion_drive`. For a
  gritty offbeat, try the existing accent LFO. Keep its curve intact.
- For a vowel on the answer, move `eq_band_cutoff` with a useful band gain, or
  sweep `phaser_center` after checking internal depth. Compare with voice
  filtering or `osc_1_wave_frame` motion. Pick the clearest version.

For a new expressive patch, decide what the player might change next.
Use a free macro such as `macro_control_1` to travel between two useful
states, e.g. soft to biting via FM depth and drive. Use `mod_wheel` for
live emphasis. Preserve existing mappings. Skip extra controls for simple
or exact sounds. Verify the resting patch works. On a copy test middle
and high settings, then restore the starting value. Check peaks, bass and
pulse. If louder masks the change, compare at matched loudness and try
level compensation. Keep intentional dynamics. Say which control to play,
when and what it changes. Flag any untested range. Wheel moves need MIDI
or a player.

## Choose an effect only for a specific job

Use `load_skill` globals for ranges. Delay repeats, reverb adds space,
chorus thickens, flanger and phaser sweep. Try compression for dynamics
or frequency shifting for metallic partials.

Use `readout` on `effect_chain_order`. Check `effectChain.order`, `enabled`
and plugin bypass `bypassed` when present. Drag pedals in FX to reorder.
Never write the raw order code.

Check switches, mix and base with `list` and `get`. Inspect every shared
source via `mod_list`, including bypassed links. Check `mod_destinations`
before `mod_connect`. Adjust existing links with `mod_set`. Read back
depth, bypass and target. Keep intentional bypass settings. On refusal
stop and inspect the matrix.

## Compare one change at a time

For clearer plucks with a lingering tail, first try a lower static delay mix.
If that loses the tail, compare a small negative, unipolar envelope route to
`delay_dry_wet` against the static version. Test overlapping notes and chords.
A new attack can duck the previous note's echoes.

Keep dry and static versions. Bypass just the new link to compare, then
restore it. Try a stronger static setting too. Use identical MIDI and tails.
Check raw peaks and bass before matching loudness by constant gain. Compare
the accent and the part to preserve. Check soft, low and high notes.
`measure` covers a single note. Report routing and measured trends only.
Compare two short bass hits and a held note. When does the accent move?
Leave the listening decision to the player. If the change masks the pulse or
adds no clear benefit, reduce it or remove the new route with `mod_disconnect`.
