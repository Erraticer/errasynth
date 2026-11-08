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
   its author thought the patch was, and reading it costs nothing. Names alone
   answer one of the three adjacency questions, though, and the reply now
   carries the other two:
   - `styles` lists the roles that actually exist with counts, so narrow with
     `style: "Pad"` instead of paging 4388 names looking for pads;
   - `meta: true` adds `author`, `style`, `styleFrom`, `description` and `tags`
     per entry. Leave it off while shortlisting - it is four strings per row and
     you only need them on the three candidates you are about to compare.

   `styleFrom` is not decoration. `"file"` means the patch states its own role
   and can be trusted. `"path"` means it was inferred from the folder it was
   filed in - usually right, occasionally a genre pack that only looks like a
   role. Say "filed under" rather than "is" when you are quoting an inferred
   one. `"none"` is 62% of this library and is filterable as `style: "none"`.
2. Pick two or three candidates, not one. `library_preset_read` shows how a
   patch was built *without* loading it, so comparing three costs less than
   committing to the wrong one.
3. Read `notes` in that answer before the numbers. It comes back beside
   `nondefault` (only the parameters that left their default), `modulations` and
   `wavetables`. A patch can differ from default in forty places; the note is
   the only part that says which three of them make it work. When `notes` is
   empty the patch is mute - judge it by `nondefault` alone and say the reason
   is being guessed.
4. `preset_load` the closest and `note_on` it. Now you know what you are
   starting from.
5. Move it toward what they asked for - one `set_many` per idea, not one
   parameter at a time.

Serum 2's `tags` ("Wavetable", "Mono", "Granular") are construction, not genre:
they answer "can this be bent into what I want", which matters at step 2, not
while shortlisting.

## Serum 1, not Serum 2

When a name looks promising and its library turns out to be Serum 2, it is not a
candidate. The Serum 2 importer is unfinished, so a patch taken from there does
not arrive as the patch it claims to be - the name would be the only part that
survives. Both `preset_list` and `library_preset_read` already keep Serum 2 out
for this reason; if you ever still see one, skip it and say why rather than
loading it. Serum 1's library is untouched by any of this and is the one this
route is built on. Serum 2's *wavetables* are a different matter and remain fair
game for the build route.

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
