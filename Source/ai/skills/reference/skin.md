---
name: skin
type: reference
scope: skin
when: 用户要改界面的颜色 —— "换个配色"、"太亮了"、"整个暗色"、"让 FX 页是橙色"、把自己的皮肤留着下次打开 —— 或者问你能改哪些颜色
tools: skin_list, skin_set, skin_save, skin_load
version: 1
---

The editor paints every surface from a table of 59 colours. You can write any of
them, see it at once, and keep the result as a skin. `skin_list` is the
vocabulary: every name, its group, the colour it holds now. Read it first - a
name you invent comes back refused, by name, and that reply is the only place
the spelling exists.

## The 59 names

Twelve **palette** colours are the instrument's base, shared by the engine view,
the dials and the keyboard. Thirteen **editor** colours are only ever painted by
this window. Seventeen **accent pairs** are one module each: `base` paints the
module, `2` is the far stop of any gradient through it.

```
background  widgetBg   headingBg   body     bodyText  headingText
border      textBg     rotaryBody  rotaryBorder  hand  arcUnselect

pageBg      offText    danger      fieldBg  fieldBgDeep  plotBg
cardBg      minor      warning     remove   keyWhite  keyBlack  keyLabel

osc  env  filter  fx  reverb  delay  voice  lfo  random  matrix
distort  eq  comp  chorus  phaser  shift  engine          (each also *2)
```

What the ones that matter paint:

| name | what it is |
|---|---|
| `background` | outside the page - the margin a page does not cover |
| `pageBg` | the page itself: the biggest area on screen |
| `widgetBg` | the surface a control sits on - cards, plates, the dock, the bar |
| `fieldBg` / `fieldBgDeep` | a field cut *into* a surface: text boxes, input wells |
| `plotBg` | behind every graph - oscillators, filters, envelopes, the roll grid |
| `cardBg` | a message lying *on* a page, one step above `pageBg` |
| `body` / `bodyText` | ordinary text, and the colour it is drawn in |
| `headingBg` / `headingText` | the same pair for titles and the bar |
| `rotaryBody` / `rotaryBorder` / `hand` / `arcUnselect` | a dial: face, rim, pointer, un-reached ring |
| `offText` | a control that is switched off - its own colour, not a dim `bodyText` |
| `danger` / `warning` / `minor` / `remove` | states: failure, caution, footnote, deletable |

## How to use it

1. `skin_list` - read the names and what they hold. That is your "before", and
   it is what makes a change describable afterwards.
2. `skin_set` with a `values` map. One call for a coherent set beats five:
   `{"pageBg": "#ff101014", "widgetBg": "#ff1b1b20"}` is one idea and one repaint.

Nothing is written to disk until `skin_save`, and undo takes a live change back,
so `skin_set` is safe to show a direction. Do not save unless they have seen the
result and want it kept: a skin saved without their agreement is a file they find
in their SKIN menu with no memory of asking for it. Save under a name they would
recognise. To go back, `skin_load` the skin `skin_list` named as `skin` - do not
guess at the old hex.

## Contrast is the one thing that breaks a skin

The table has no notion of legibility: `bodyText` and `pageBg` are independent,
and setting both the same produces a window with no text on it. Nothing refuses
it, so the rule is yours.

- Text on a surface needs a clear step, not a nudge. `bodyText` against
  `body`/`widgetBg`/`pageBg` matters most; `headingText` against `headingBg` second.
- A dark scheme wants dark `pageBg` *and* dark `widgetBg` with light text; a
  light one the reverse. Half of each reads as a rendering bug, not a style.
- Keep `offText` distinguishable from `bodyText`, or off looks on.
- Accents carry each module's identity: keep `osc`, `filter`, `fx` apart, and
  keep each `2` a neighbour of its `base`.

If they ask for something unreadable - white on white, everything one value - say
so in a line and offer the nearest thing that works, rather than applying it.

## What this does not reach

The shape half of a skin - corner radius, the neumorphic lighting model, the light
direction - is not in these 59 slots and has no tool. Neither is the per-region
`sections` override that lets one region look unlike the rest. A request about
shape ("sharper corners") is out of reach - say so rather than faking it.
