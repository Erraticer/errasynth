---
name: route_borrow
type: howto
scope: []
when: 用户要一个音色，而他们自己的库里可能已经有贴近的 —— 先查库，再说别的（这是优先级最高的一条路）
tools: preset_list, preset, library_preset_read, library_list, preset_load, list, set, set_many, mod_connect, note_on, sound_off
version: 1
---

# borrow - start from something that already exists

## When this is the route

Their own library probably holds something adjacent. Adjacency is by instrument
family, by role in a track, and by mood - the three ways a producer files
sounds. This route comes first because a patch somebody already shaped carries
taste that a from-scratch build has to invent.

It is **not** the route when the library holds nothing close, when the request
is a sound no preset could be (a specific room, an object struck), or when they
say "from scratch".

## The sequence

1. `preset_list` - read the **names** before loading anything. A name is what
   its author thought the patch was, and reading it costs nothing.
2. Pick two or three candidates, not one. `library_preset_read` shows how a
   patch was built *without* loading it, so comparing three costs less than
   committing to the wrong one.
3. `preset_load` the closest and `note_on` it. Now you know what you are
   starting from.
4. Move it toward what they asked for - one `set_many` per idea, not one
   parameter at a time.

## What goes wrong

- Nothing was changed. Loading a preset and handing it back is forwarding, not
  borrowing; if nothing needed changing, this was not a sound design request.
- Everything was changed. At that point it is the build route and saying so
  would have been faster.
- Three presets were loaded in a row and none were listened to. Each
  `preset_load` replaces the sound, so a comparison nobody heard is not one.

## Done when

You can name the preset you started from, the two or three controls you moved,
and why - "their `Warm Keys`, opened the filter and slowed `env_1` down".
