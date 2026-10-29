---
name: modulation
type: explanation
scope: []
when: 用户问调制矩阵 / LFO / 包络 / 随机源是怎么工作的，或者要求"让它动起来""加点调制"却没说要连什么
tools: mod_connect, mod_disconnect, mod_list, mod_set, mod_curve, mod_sources, mod_destinations, list, set, get
version: 1
---

Setting a control fixes it. Connecting a modulation source to a control makes
that control move, and its own value becomes the **centre** the movement happens
around. That last part is the one people get wrong.

## The centre, not the floor

If `filter_1_cutoff` is 62 and you connect `env_2` to it at amount 0.5, the
filter does not sit at 62 and rise. It swings around 62, where the swing goes
depending on `modulation_N_bipolar`. So before connecting anything, `get` the
destination and make sure its current value is a sensible centre - otherwise the
sound gets quieter or duller and it looks like the modulation did nothing.

## What a connection is

    mod_connect { source: "lfo_1", destination: "filter_1_cutoff", amount: 0.3 }

- **source** is a generator. They come in families: `env_1` .. `env_6`,
  `lfo_1` .. `lfo_8`, `random_1` .. `random_4`, `macro_control_1` ..
  `macro_control_4`, plus the per-note and per-controller sources `note`,
  `velocity`, `aftertouch`, `mod_wheel`, `pitch_wheel`, `lift`, `slide` and
  `stereo`. `mod_list` reports the ones this engine actually built - the list is
  assembled from the modules that exist, so it is the honest answer.
- **destination** is any control name, including one nothing has touched yet.
- **amount** is -1..1. Connecting is a wire, not a value: a connection at
  amount 0 moves nothing, which is why the port gives a bare `mod_connect` a
  default of 0.25.

## Every connection has four knobs of its own

Connections occupy slots, and each slot is addressed with its own controls,
`modulation_1_...` up to the engine's limit:

| control | range | what it does |
|---|---|---|
| `modulation_1_amount` | -1..1 | depth and sign; a negative amount inverts the source |
| `modulation_1_bipolar` | 0..1 | off: the source pushes one way from the centre; on: it swings both ways |
| `modulation_1_stereo` | 0..1 | off: every voice moves together; on: per voice, which is what makes it wide |
| `modulation_1_bypass` | 0..1 | suspends the connection without losing it |

Slots are assigned in connection order, and a slot number is **not an identity**:
disconnect and reconnect, and the same pair can come back in a different slot.
Both counts come back from `mod_connect` and `mod_list` - `slot` from 1 (the
number `mod_curve` and the matrix page use), `index` from 0. `mod_curve` takes
either. To change the depth, `mod_set` the pair; do not disconnect and reconnect,
because the reconnect can land elsewhere and take the curve with it.

## Which source to reach for

- **A shape that follows the note** - an envelope. `env_1` is already the
  amplitude envelope, so use `env_2` .. `env_6` for anything else.
- **Something repeating** - an LFO. `lfo_N_frequency` is exponential (-7..9) and
  pairs with `lfo_N_fade_time` (seconds) to bring it in gradually.
- **Something that never repeats** - `random_1` .. `random_4`.
- **Something the user turns by hand** - `macro_control_1` ..
  `macro_control_4`. This is the right answer when they say they want to control
  it themselves later.

## What goes wrong

- `unknown modulation source` / `not a modulation destination` - both names are
  validated before connecting, because an unknown destination once reached the
  audio thread as a null pointer. The rejection now appends the nearest names,
  but `mod_sources` and `mod_destinations prefix=` are the authoritative lists.
- `no such connection` from `mod_set` or `mod_curve` - the reply quotes the
  matrix as it stands, so compare against that rather than retyping the pair.
- Nothing moves: `modulation_N_amount` is 0.
- The sound got worse in a way that is hard to name: the amount pushed the
  centre somewhere unwanted. Cut the amount in half before redesigning - depth
  is the usual culprit, not the choice of source.
