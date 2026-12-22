# Build an ErraSynth effect with an external agent

Run commands in a writable copy of the kit's `faust` directory. Keep its sibling
`Source/usermod/libm_shim.h` in place. The compiler uses the host's import list.
This workflow needs a shell, Node.js 18+ and npm. It does not require a model
key, an ErraSynth project, a DAW or access to the user's presets.

1. Read the user's effect request and confirm the intended signal path. Choose
   a fresh ASCII identifier such as `wide_tape` (letters, digits and underscores,
   starts with a letter or underscore). Avoid existing module names.
2. If dependencies are missing and `offline/` is present, run
   `npm ci --offline --ignore-scripts --no-audit --no-fund` once. A lightweight
   kit without that folder needs a warm cache or network access. In that case
   omit `--offline` when online. Use `npm.cmd` if PowerShell blocks npm.ps1.
3. Run `node module.mjs new wide_tape`. Edit only the returned
   `source` path (`work/wide_tape.dsp`). Leave factory `src/` and `out/` alone.
   Keep parameters stable across revisions. Use 1 input and 1 output for
   independent channels or 2 inputs and 2 outputs for stereo. The first 8
   controls in the compiled JSON order support modulation. If present,
   mix=0 and bypass=1 should pass the original signal.
4. Run `node module.mjs build wide_tape`. Read the JSON result on stdout
   and diagnostics on stderr. A nonzero exit means failure. Fix the DSP
   and retry. Never substitute a previous build or relax the checks.
5. Return the source, output folder and test results. Explain the controls
   and any remaining uncertainty about CPU, level and musical behaviour.
   Keep the .wasm and its sibling .json together. Do not open, install,
   overwrite or load a module without the user's request. A successful
   offline check alone does not validate a full mix or real-time performance.

For optional artwork or custom knobs follow [UI_GUIDE.md](UI_GUIDE.md).
The editor can load a reviewed build through MODULES → LOAD .WASM.
The normal user library is the Modules subfolder under ErraSynth's selected
content directory. For a new build, ask before copying the complete output
folder into that library. Never replace a module referenced by an existing project.

## Control an installed module

If get_status reports capabilities.moduleRack, call `modules` with action=list.
An older Bridge or plugin may require manual loading. Use only an installed key
from available, after approval. Check factory: and user: separately, even if the
names match. Building and installing files are separate from rack control.

For MCP writes supply instance="port:..." and the returned instanceId. A pinned
Bridge --session supplies both automatically. Example session payloads follow.

- `{"action":"load","key":"user:amber_drive"}`
- `{"action":"set","moduleId":0,"address":"/amber_drive/drive","value":3.5}`
- `{"action":"move","moduleId":0,"position":1}`
- `{"action":"remove","moduleId":0}`

Replace example IDs and addresses with the actual response. Position starts
at 1. Use writable native ranges and keep the lane for modulation. The base
is distinct from the instantaneous pending value. A declared bypass parameter
uses its own address. Do not simulate bypass on modules lacking it. Re-list
after undo, redo, session changes or a timeout. Never automatically retry a
write. Removing fades on audio blocks. Check state again during playback.
The host project retains the rack and depends on its files. An instrument
preset alone does not retain it. Isolated instrument analysis excludes user
effects. If you cannot hear the actual output, report state only and let
the user audition it.

## Compare one effect offline

When `moduleMeasure` is available, list the rack and target the current moduleId.
Use `modules` with `{"action":"measure","moduleId":0,"input":"tone"}` in
a pinned session, replacing 0 with the actual ID. This uses the loaded program
and base values in a new instance without recording, playback or other modules.
No live automation, rack modulation or effect history is reproduced.

- tone compares gain on soft and loud 250 Hz steps and reads H2 through H8
  relative to the fundamental. These projections can include noise.
- noise compares eight frequency bands with a repeatable input.
- note renders the instrument once (optional MIDI note and velocityMidi).
  Random voices may vary between calls. FX uses tone or noise.
- Check silence, both peaks and overFullScaleSamples first. Sample differences
  include delay and gain. Null ratios have insufficient signal.
- Optional wavDir must be an existing absolute output folder. The raw dry/wet
  floats preserve gain. Prefer matchedDry and matchedWet for listening if
  present. RMS matching only attenuates and cannot equalize perceived loudness.
  If unable to hear audio, report measurements and leave preference to the user.

## 中文提示词

请用这个工具包帮我写一个轻微饱和效果器，有 Drive、Tone、Mix 三个旋钮。
先阅读 faust/AGENT.md，使用一个新名字，在工作副本里编译和离线检查。
把效果、参数、测试结果和生成文件夹告诉我，留给我手动试听。
