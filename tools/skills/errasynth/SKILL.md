---
name: errasynth
description: Use ErraSynth to make, edit, save or verify sounds, presets, wavetables and modulation in the standalone app or a DAW. ErraSynth 外部连接、实例发现、音色设计、波表编辑、预设制作。Skip unrelated synthesis and source development.
---

Use the local ErraSynth control interface before operating the GUI for sound design. Respect explicit requests for mouse-only work. A request to design a sound does not authorize installing tools or changing global settings.

<!-- installed-bridge -->

- If the user pasted an ErraSynth session prompt, use its specified target and verify its instanceId. Stop on a stale ID.
- If MCP tools are connected, start with list_instances. Otherwise run the installed Bridge with --discover, a read-only operation. Use the installed path above as a literal filename after decoding the JSON string. For an exported copy, look up the AgentBridge directory under HKCU or HKLM Software\ErraSynth and append ErraSynthBridge.exe. Avoid guessing the port or using an arbitrary copy from PATH.
- With Bridge 1.8+, state=ready includes patch.oscillators, routes, patternNotes, capabilities and workflow. Verify the preset. Skip duplicate status calls. In CLI reuse the selected sessionArgs as literal arguments. With multiple instances confirm a target first. If partial or busy, inspect before editing. Older Bridges need get_status.
- When strictBatch is true, prefer set_parameters with strict=true and numeric values. Never silently retry a rejected batch in legacy mode.
- Bridge 1.8.1+: append --help to the CLI session for tool names and styles. Query several groups in one list_parameters(prefixes=["osc_1_","env_1_"]). Serialize patch operations. In CLI check exit code 0 for success. set_parameters returns a map without ok. For an A/B check capture an isolated repeats=3 report before editing, then call analyze_preset(compareTo=report). Interpret only the relevant metric. Overlap is inconclusive. Use Pad for ambient pads.
- Match the intended instance by port, process and preset. If ambiguous, ask. No instances means open the synth first. If the client cannot run local programs, use AI > External Agent > Copy MCP Config. A desktop agent with an older Bridge can use Copy Prompt if available.
- In PowerShell use & $bridge --session $port $id with the chosen port and instanceId from discovery. Reuse this prefix with get_status, --guide frames or --describe TOOL. Pass one UTF-8 JSON object using TOOL --file PATH or TOOL --stdin. Example: '{"action":"status"}' | & $bridge --session $port $id wavetable --stdin. Session mode pins the target. Never switch targets after a failed call.

1. With MCP, call list_instances. Identify the intended preset and pin instance="port:NNNN" on every call. Multiple plugins may share a PID. When ambiguous, stay read-only. Use get_status only for missing details or a selected target.
   For sound design read errasynth://guide/design or --guide design. With Bridge 1.9.1+ request get_status with {"design":true} for oscillator paths, filter states and shared modulation. Inspect unavailable, bypass and amount before changing a shared source. Use list_parameters prefixes for full group metadata, get_parameter names for current values. Expand to the full schema whenever needed.
2. Before replacing existing work, use save_preset(snapshot=true) to a fresh .errasynth path when saveSnapshot is supported and preserve the pattern separately. Preserve unrelated routes. Parameter reset is partial.
3. For material, use wavetable search with rank bright, dark or moving, then load its relative path into oscillator 1–3. Alternatively generate from harmonics and endHarmonics. Check renderId and frame count.
4. To edit a Wave Source, call wave_frame get, preview then set with the returned revision. If stale, inspect again. Timeline positions are 0–255. Insert only at unoccupied positions. Morph applies to the whole group. Read back the source and rendered identity.
5. For motion, preview lfo_shape before set. Check existing routes before connecting lfo_1 to osc_1_wave_frame. Editing the curve affects all its destinations.

For a requested WAV use export_result (Bridge 1.9.3+ session or sound profile) with fresh wav and preset (.errasynth) paths. It writes a JSON sidecar and suspends audio for one offline note. Avoid during playback or recording. No listen permission needed.

Verify state first. When get_status reports isolatedAnalysis, prefer analyze_preset(isolated=true) for the loaded instrument. It briefly locks audio for a snapshot and excludes the user rack. Do not silently retry with the live renderer if busy or unsupported. For measurable changes use analyze_preset with repeats=3 and identical note, velocity and duration. Compare ranges. For edit attribution on Bridge 1.9.2+ add trackChanges=true to the isolated repeated baseline. Pass the intact returned object as compareTo after edits. Inspect comparison.changes, signal and metric ranges. Optional directions such as {"centroidHz":"higher"} check numerical trends only. Avoid inferring causality or taste. For slow motion use repeats=1 and seconds=6..30, then inspect segments. For subjective goals offer A/B listening. Only use listen if the model can actually open the captured WAV. Describe measurements as measurements.

Read MCP resources as needed. Use errasynth://guide/wavetable for source selection, errasynth://guide/frames for partials, errasynth://guide/feedback for evaluation and errasynth://guide/full for the complete Chinese reference.

Only when asked to profile performance, check callbackMeter, bind the instance and append --monitor 30 (Bridge 1.8.2+). MCP performance start resets the report, read snapshots it and stop freezes it. Stop your own measurement when finished. Callback budget is not system CPU or an audible dropout count.
