# third_party/vst2sdk —— VST2 接口头文件（只用于本机构建，不要提交到公开仓库）

## 这是什么

`pluginterfaces/vst2.x/` 下的三个头文件是 **Steinberg VST SDK 2.4** 的原始接口定义：

| 文件 | 大小 | 用途 |
|---|---|---|
| `aeffect.h` | 18,583 B | `AEffect` 结构、`AEffectOpcodes`、`VstInt32` 等基础定义 |
| `aeffectx.h` | 65,211 B | VST2 扩展：`VstEvents` / `VstMidiEvent` / `VstParameterProperties` / `AEffEditor` … |
| `vstfxstore.h` | 5,398 B | 预设存取（`VstPatchChunkInfo`） |

JUCE 的 VST2 包装器（`juce_audio_plugin_client_VST2.cpp`）要 `#include "pluginterfaces/vst2.x/aeffect.h"` 和
`"pluginterfaces/vst2.x/aeffectx.h"`，所以这两个文件缺一不可。

## 来源

- 路径：`https://raw.githubusercontent.com/gyohng/NewJucePluginTemplate/main/JUCE/modules/juce_audio_processors/format_types/VST3_SDK/pluginterfaces/vst2.x/`
- 本地下载时间：2026-09-24
- 校验：
  - `aeffect.h`    md5 `a76259b10362...`
  - `aeffectx.h`   md5 `44c48b086b51...`
  - `vstfxstore.h` md5 `951d68721eb1...`
- 文件头自带标注：`Project: VST SDK / Version: 2.4 / (c) 2016, Steinberg Media Technologies GmbH`

**背景**：JUCE 从 5.4.0 起不再内嵌 VST2 SDK；Steinberg 也已停发 VST2 授权，
官方下载页与 vst3sdk 的 git tag 都不再提供。此处的副本取自一个仍保留该目录的 JUCE 分支。

## ⚠️ 许可注意事项（重要，别踩）

`aeffect.h` 的 LICENSE 段原文写着：

> This Software Development Kit may not be distributed in parts or its entirety
> without prior written agreement by Steinberg Media Technologies GmbH.

也就是说：

- ✅ **本机构建、编译出 `.dll` 用**：这是业内的普遍做法
- ❌ **不要把这几个头文件 commit 到公开仓库** —— OpenSynth 是 GPLv3 开源项目，
  一旦推上去就是在分发 VST2 SDK
- ❌ 也不要在产品名/宣传里使用 "VST" 商标

`.gitignore` 里应确保排除本目录（或至少排除 `pluginterfaces/`）。
只发布编译产物（`OpenSynth.dll`）是没问题的。

## 另一个备选（如果想彻底避开 Steinberg 许可）

`https://github.com/Xaymar/vst2sdk` 是 **BSD-3-Clause 的 clean-room 重写版**，
但它是 header-only 且把类型名全改了（`vst_speaker_arrangement_t` 之类），
**JUCE 的包装器编译不过**，除非自己写一层名字映射。本次没有采用。

## 怎么用

`opensynth/CMakeLists.txt` 里：

```cmake
juce_set_vst2_sdk_path("${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst2sdk")
juce_add_plugin(OpenSynth ... FORMATS VST3 Standalone VST)
```

`juce_set_vst2_sdk_path` 必须在 `juce_add_plugin` **之前**调用，
并且只在 `TARGET juce_vst2_sdk` 存在时 JUCE 才认 `VST` 这个格式。
