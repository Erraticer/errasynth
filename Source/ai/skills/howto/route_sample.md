---
name: route_sample
type: howto
scope: []
when: 用户要一个合成器做不出来的声音 —— 真实空间、人声、物体敲击、带场所感的纹理（第二条路，也只有这一类才用它）
tools: generate_sample, list, set, set_many, mod_connect, library_wavetables, library_wavetable_load, note_on, sound_off
version: 1
---

# sample - the clip is the sound

## When this is the route

Only for what synthesis cannot reach: a real room, a voice, an object struck,
weather, a texture that carries a place in it. The test is whether the sound's
identity lives in **where it was recorded from** - the material, the room, the
performance - rather than in how it was shaped. If a filter and an envelope
could get there, it is the build route.

## The sequence

1. `generate_sample`, described as what it **is**, not as what it sounds like
   to you: say what it is made of and where it is. The prompt is the sound.
2. **Strip the synth back** so the clip is what is heard - oscillators down,
   filter out of the way, the sample actually the source. A clip sitting under
   two live oscillators is a clip nobody hears.
3. Check what the recording already supplies. Keep it dry if it fits.
   For a specific change in space or movement, `load_skill` shape_with_fx.

## What goes wrong

- Nothing sounds different: the oscillators were still up over the sample.
- The clip is used as texture on top of a synth patch. Then it is decoration
  and the route failed - either commit to the clip or go back to build.
- Extra reverb obscures the room already captured in the clip.

## Done when

With the synth stripped, the sound is recognisably **that thing** - the room,
the strike, the voice - and the effects still on it are ones you chose for the
mood rather than ones that happened to be there.
