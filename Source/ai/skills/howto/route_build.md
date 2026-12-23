---
name: route_build
type: howto
scope: []
when: 从零设计可演奏音色，或在默认预设上搭建声源与调制
tools: list, set, set_many, mod_connect, mod_disconnect, library_wavetables, library_wavetable_load, note_on, sound_off
version: 2
---

# Build a playable sound

Use this route when the player asks to build from scratch or no existing
patch fits. Respect requests to use the current table or leave effects alone.

## Plan the gesture

1. `load_skill` shape_with_fx if needed. Pick a test phrase for the role.
   Identify what stays stable and the gesture the player should hear.
   Consider two plausible ways to make it and build the better fit. For
   variations, change the mechanism if the player wants distinct characters.
   Preserve the method, timing and tone of a close match when known.
2. Pick the source by ear or by the desired behaviour. These are alternatives.
   - For a ragged metallic attack, let an envelope open FM briefly on a
     simple carrier. Check input slots with `load_skill` oscillators. Compare
     with a bent wave into a resonant voice filter for a rounder accent.
   - For a rolling Reese, try slight detuning above a stable bass layer.
     Check beating across pitches. A synced filter pulse gives steadier timing.
   - For a vowel answer, move formants over a harmonically rich fixed wave
     or revisit contrasting table positions with a shaped LFO. Avoid baking
     a whole phrase into a table by default.
   - For a clean sub, focus on note lengths and amplitude. Static is fine.
   Check the current table before using `library_wavetables` and
   `library_wavetable_load`. Check pitch, level and signal path.
3. Set the note shape with `env_1_*` and the voice filter as needed.
   Check the actual filter model and range with `list`.
4. On a multi-frame table, compare a fixed
   position with a bounded return through useful positions. Vary the timing
   or depth before reaching for more frames. A longer sweep fits a reference
   that actually evolves that way. A single frame needs another source of
   change, such as the filter or oscillator distortion.
5. Test a short note and a held one across the intended register. Check that
   the pulse survives at normal playing levels and the low end remains stable.
   A separate low oscillator may still pass through the same global effects.

`make_a_pad` is this sequence worked through on one sound, with numbers. Read it
before your first pad.

## Hand it back

Explain the main gesture and how to change it. If it needs a wheel move,
describe when to play it. For expressive patches, give the player a way to
vary a musical feature while the rhythm and fundamental hold. If a control
only makes the result louder, compare at matched loudness before keeping it.
