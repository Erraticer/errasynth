# VST2 SDK 本地构建说明

本目录只保留说明和忽略规则。**请勿将 Steinberg VST2 SDK 文件提交到仓库或放入源码附件。**
本目录的 `.gitignore` 忽略 `pluginterfaces/`，其他路径下的副本仍需单独检查。

## Windows 构建

默认只生成独立版（Standalone）和 VST3。即使存在本地头文件，VST2 也需显式开启。
本地构建 VST2 时，请在配置命令中添加 `-DERRA_BUILD_VST2=ON`。已配置目录保留原缓存值。
[项目 CMake 配置](../../CMakeLists.txt) 仅在 `pluginterfaces/vst2.x/` 下同时检测到
`aeffect.h` 和 `aeffectx.h` 时，才为乐器添加 VST2 目标（JUCE 格式名为 `VST`）。
启用 ErraSynth FX 时，FX 也沿用这一判断。

## 发布前核验

[Steinberg 官方 Licensing FAQ](https://steinbergmedia.github.io/vst3_dev_portal/pages/FAQ/Licensing.html)
的 **Specific VST 2** 一节分别说明了公开插件源码和分发二进制文件的条件。
发布 VST2 插件前，发行者须核实自身是否在 2018 年 10 月前签署了适用的 VST2 许可协议，
确认协议涵盖拟发布的产品和分发方式，并复核与项目开源许可的相容性。
持有头文件或成功编译均不能证明拥有二进制分发权。

## 历史来源

早期构建记录中的接口文件来自第三方 JUCE 分支保留的 Steinberg VST SDK 2.4 副本。
文件头标注 © 2016 Steinberg Media Technologies GmbH。下表仅供追溯。

| 文件 | 记录大小 | 用途 |
| --- | ---: | --- |
| `aeffect.h` | 18,583 B | 基础接口与类型 |
| `aeffectx.h` | 65,211 B | MIDI 事件等扩展接口 |
| `vstfxstore.h` | 5,398 B | 预设存取结构，不参与上述 CMake 检测 |
