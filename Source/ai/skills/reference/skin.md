---
name: skin
type: reference
scope: skin
when: 用户要改界面的样子 —— "换个配色"、"太亮了"、"整个暗色"、"圆角小一点"、"别那么立体"、把自己的皮肤留着下次打开 —— 或者问你能改哪些颜色/形状
tools: skin_list, skin_set, skin_style, skin_save, skin_load
version: 3
---

The editor paints every surface from a table of 59 colours, and its *shape* from a
block of seven values. You can write both, see the result at once, and keep it as
a skin. `skin_list` is the vocabulary: each colour's name, what it paints, what it
holds now, the shape and each key's range. Read it first: an invented name comes
back refused, and that reply is the only place the spelling exists.

## The 59 colours

Twelve **palette** colours are the instrument's base; thirteen **editor** colours
are painted only by this window; seventeen **accent pairs** are one module each -
`base` paints the module, `2` is the far stop of its gradient.

`skin_list` carries a `use` line per slot - the only place that says which is the
page and which is the text. Four decide most of the picture: `pageBg` (the page),
`widgetBg` (what controls sit on), `plotBg` (behind every graph), `bodyText` (the
text). Settle those before the other 55.

## The other half: shape

The 59 slots are colour only. `skin_style` writes the `style` block: `shape`
(`neu` shades surfaces from a light at the top left, `flat` draws plain borders),
`radius`, `shadow` (how far the shading spreads), `depth` (how dark it is, 0-6),
`lightBias` (0 = light straight above, 1 = 45 degrees from the top left), and
`light` / `dark` - the highlight and shadow colour of every raised surface.

**A dark skin that skips this fails.** The window ships `light: #ffffff` and
`depth 3`, so recolouring the page dark leaves a white highlight sitting on top of
it. That does not read as a style, it reads as a rendering fault. A dark request
is both halves in the same turn: `skin_set` the colours *and* `skin_style`
`{"shape": "flat", "light": "#ff2a2f36", "dark": "#ff0b0d10", "depth": 1.5}`.
`light` has to stay far enough above `pageBg` for edges to read; `depth` below 1
makes a dark page look flat rather than deep.

`font` is read only: the family resolves when the window is built, so it takes a
save and a reload, not a command.

## How to use it

1. `skin_list` - the names, the current shape. That is your "before", and what
   makes the change describable afterwards.
2. `skin_set` with a `values` map, and `skin_style` when the shape has to move.
   One call for a coherent set beats five: `{"pageBg": "#ff101014", "widgetBg":
   "#ff1b1b20"}` is one idea and one repaint.

Nothing hits disk until `skin_save`, and undo takes a live change back: both are
safe to show a direction. Save only when they have seen the result and want it
kept: a skin they did not ask for is a file in their SKIN menu with no memory of
it. To go back, `skin_load` the skin `skin_list` named as `skin` - do not guess at
the old hex.

## Contrast is the one thing that breaks a skin

The table has no notion of legibility: `bodyText` and `pageBg` are independent,
and setting both the same gives a window with no text. Nothing refuses it, so the
rule is yours.

- Text needs a clear step, not a nudge: `bodyText` against `pageBg`/`widgetBg`
  most, `headingText` against `headingBg` second.
- A dark scheme wants dark `pageBg` *and* dark `widgetBg` with light text; a
  light one the reverse. Half of each reads as a rendering bug, not a style.
- Keep `offText` distinguishable from `bodyText`, or off looks on.
- Accents carry each module's identity: keep `osc`, `filter`, `fx` apart, and
  keep each `2` a neighbour of its `base`.

If they ask for something unreadable - white on white, one value - say so and
offer the nearest thing that works.

## What a section pins

A skin may pin colours and shape to one region - the dock darker than the page. `skin_list` names them: `sectionsInUse`, a `sections` block, and
`overriddenIn` on each slot they pin. A pinned slot still accepts `skin_set`, but
the reply's `shadowed` names the regions that will not follow, and `skin_style`
answers `pinned` the same way. Say the region keeps its own colour rather than
writing it twice. Setting one is a file edit: refuse that half, offer the global
change.
