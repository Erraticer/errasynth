# Contributing to ErraSynth

We welcome contributions in English or Chinese. A short reproduction in a
specific DAW can be as useful as a code change.

欢迎用中文或英文交流。小修复、文档、翻译和测试可以直接发 PR。新功能、架构调整，
以及会改变声音、预设兼容性或 Agent 行为的修改，请先开 Issue。提交时说明改了什么、
如何验证，还有哪些环境没有测到。如果只是报告问题，不需要编译合成器。

## Choose a starting point

- [Report a bug](https://github.com/Erraticer/errasynth/issues/new?template=bug_report.yml)
  with the shortest steps you can repeat. If an issue already exists, add
  your host, version and observations there.
- [Suggest a feature](https://github.com/Erraticer/errasynth/issues/new?template=feature_request.yml)
  by describing the musical task and what gets in the way. For example,
  explain which two sounds you want to compare and what should keep playing.
- Send a focused fix, test, translation or documentation improvement directly.
  For a larger change, open an issue first so we can discuss compatibility
  and scope before you invest time in implementation.

## Send a pull request

1. [Fork ErraSynth](https://github.com/Erraticer/errasynth/fork). Create a
   branch from the latest `main` in your fork.
2. Keep the change focused on one problem. Leave out build products, host
   settings, API keys, private sessions and third-party SDK files.
3. Run the checks relevant to your change. State what you tried and anything
   you could not test. A documentation fix does not need an audio build.
4. Push to your fork and [compare your branch](https://github.com/Erraticer/errasynth/compare)
   against `Erraticer/errasynth:main`. Link the issue if there is one.
   Maintainers review changes before merging. Review times vary.

## What to test

| Change | Useful evidence |
| --- | --- |
| UI or skins | Before and after screenshots at the same scale. Check light and dark themes where possible. |
| DSP, sampling or modulation | Same input, MIDI, sample rate and buffer size before and after. Describe audible differences and any CPU trade-off. |
| Hosts and presets | OS, CPU architecture, host version and plug-in format. Save, close and reopen a small project. |
| Agent integrations | The command, expected outcome and actual result with private data removed. Check that a failed request leaves the patch intact. |
| Documentation | Open the changed links and try the commands where applicable. |

For native changes, start with the [build notes](README.md#building) and
[dependency patches](patches/README.md). The patched JUCE and Vital trees
live outside this repository. With a configured build directory, you can
build one target without running the installation script.

```sh
cmake --build build --config Release --target ErraSynth_Standalone
```

Replace `build` with your configured directory. For control or Agent changes,
these offline checks work from the repository root without a running synth.

```sh
python tools/check_surface.py
python tools/validate_agent_docs.py
```

## Audio, files and privacy

Use material you can share. A short original recording or a minimal preset
is usually enough. If a commercial sample is involved, describe how to
reproduce the issue with a generated tone or another freely available sound.
Check logs and screenshots for keys, local paths and account details before
posting. GitHub issues and pull requests here are public.

See the [project licence and third-party notices](README.md#license) before
contributing code or assets. Credit the source and include permission or
licence information for any bundled third-party material.
