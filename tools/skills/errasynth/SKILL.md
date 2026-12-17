---
name: errasynth
description: Design, edit, or verify ErraSynth patches, wavetable keyframes, LFO curves and modulation through ErraSynth Agent Bridge or MCP. Use for ErraSynth tasks, including DAW instances.
---

If given a copied ErraSynth prompt, verify the local bridge path and use its --session PORT ID command first. It returns read-only status and usage. Reuse that prefix with --describe TOOL, --guide frames or TOOL --stdin and a UTF-8 JSON object. The session pins the instance. Stop on a stale ID and request a new prompt. Only make requested changes.

Otherwise use connected MCP tools. If unavailable, ask the user to open AI > External Agent > Copy Prompt for a local desktop agent, or Copy MCP Config for persistent integration. A skill alone does not connect the host.

1. With MCP, call list_instances. Identify the intended preset and pin instance="port:NNNN" on every call. Multiple plugins may share a PID. When ambiguous, stay read-only. Check capabilities with get_status.
2. Before replacing existing work, save a new preset and preserve the pattern separately. Preserve unrelated routes. Parameter reset is partial.
3. For material, use wavetable search with rank bright, dark or moving, then load its relative path into oscillator 1–3. Alternatively generate from harmonics and endHarmonics. Check renderId and frame count.
4. To edit a Wave Source, call wave_frame get, preview then set with the returned revision. If stale, inspect again. Timeline positions are 0–255. Insert only at unoccupied positions. Morph applies to the whole group. Read back the source and rendered identity.
5. For motion, preview lfo_shape before set. Check existing routes before connecting lfo_1 to osc_1_wave_frame. Editing the curve affects all its destinations.

Verify state first. For measurable changes use analyze_preset with repeats=3 and identical note, velocity and duration. Compare ranges. For subjective goals offer A/B listening. Only use listen if the model can actually open the captured WAV. Describe measurements as measurements.

Read MCP resources as needed. Use errasynth://guide/wavetable for source selection, errasynth://guide/frames for partials, errasynth://guide/feedback for evaluation and errasynth://guide/full for the complete Chinese reference.
