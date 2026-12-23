---
name: modulation
type: explanation
scope: []
when: 用户问调制矩阵 / LFO / 包络 / 随机源是怎么工作的，或者要求"让它动起来""加点调制"却没说要连什么
tools: lfo_shape, mod_connect, mod_disconnect, mod_list, mod_set, mod_curve, mod_sources, mod_destinations, list, set, get
version: 1
---

## Check the base position

With a normal 0..1 envelope and a straight curve, a positive unipolar link
raises `filter_1_cutoff` from its base value. A negative amount lowers it.
A bipolar link centres that motion around the base. Check the curve, other
links and room at each end. Use `get` for the base and check motion during
playback before changing the depth.

## What a connection is

    mod_connect { source: "lfo_1", destination: "filter_1_cutoff", amount: 0.3 }

- Check `mod_sources` for generators and `mod_destinations` for targets.
  Use `mod_list` to see existing connections. Zero depth gives no motion.

## Every connection has four knobs of its own

Connections occupy slots, and each slot is addressed with its own controls,
`modulation_1_...` up to the engine's limit:

| control | range | what it does |
|---|---|---|
| `modulation_1_amount` | -1..1 | depth and sign; a negative amount inverts the source |
| `modulation_1_bipolar` | 0..1 | off: the source pushes one way from the centre; on: it swings both ways |
| `modulation_1_stereo` | 0..1 | on reverses the modulation sign in the right channel |
| `modulation_1_bypass` | 0..1 | suspends the connection without losing it |

For `mod_curve` use the source and destination pair or the one-based slot.
The reported index is zero-based. Change depth on the pair with `mod_set`.
Reconnecting can move a link and lose its curve.

A remap acts on a single connection. Its x is the source value, so a triangle
visits the same value twice per cycle. Its y is screen position. At a control
point use y = 1 - desired output. For a late rise try
`[[0,1],[0.68,1],[0.92,0.12],[1,0]]`. Check the first and last `samples`
from `mod_curve` with `op=get` for outputs near 0 and 1 before judging timing.
Check the source phase, polarity and depth separately. This coordinate rule
applies to the remap only.

## Editing a shared LFO

Inspect `mod_list` and read `lfo_shape` with lfo 1..8 and op=get. Changing
the source affects every destination. Use a spare LFO or a remap on one link
when other destinations must keep their movement.

For a delayed accent, try op=preview with points
`[[0,0],[0.36,0],[0.50,1],[0.68,0],[1,0]]` and smooth=true. Phase increases
from 0 to 1. Level 0 is low and 1 is high. The optional third number is power
from -20 to 20. Check the 33 levels (middle index 16), then use op=set with
the same arguments and read back. Keep the original smoothing when editing
unless changing it intentionally. Set rate, sync and retrigger separately.

## Which source to reach for

- **A shape that follows the note** - an envelope. `env_1` is already the
  amplitude envelope, so use `env_2` .. `env_6` for anything else.
- **Something repeating** - an LFO. `lfo_N_frequency` is exponential (-7..9) and
  pairs with `lfo_N_fade_time` (seconds) to bring it in gradually.
- **Something that never repeats** - `random_1` .. `random_4`.
- **Something the user turns by hand** - `macro_control_1` ..
  `macro_control_4`. This is the right answer when they say they want to control
  it themselves later.

## Troubleshooting

Check `mod_sources` and `mod_destinations` for rejected names and `mod_list`
for missing connections. For a stuck target check depth, bypass, source
activity and target limits. Try half the depth if movement is excessive.
