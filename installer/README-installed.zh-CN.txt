ErraSynth —— 已安装
===================

安装程序已经把所有东西放到该放的位置了，不需要再手工拷贝任何文件 ——
重启你的宿主（DAW）并重新扫描插件即可。

ErraSynth Sessions
------------------
勾选安装预设后，安装器会把含 MIDI 的预设添加到当前账户的内容库。
在 PRESETS 查找 ErraSynth Sessions。已有同名文件会保留。导入中断或要给
另一账户添加预设时，用目标账户普通权限运行安装目录里的 Sessions\AddSessions.exe。
请编辑个人库中的副本。程序目录中的模板会在升级时更新，卸载时移除。

六个出厂效果模块包括 Tidefold 和 Tide Teeth。个人库中的同名模块和面板优先。
备份宿主工程时，请一并备份模块目录。

制作自己的效果器请打开 MODULES > FAUST GUIDE。先把整个 ModuleKit 文件夹
复制到文档目录，再打开 START_HERE.html 查看入门步骤。

连接外部 Agent
--------------
Windows 乐器安装器每次都会安装或更新 Agent Bridge，仅安装 VST3 时也一样。
安装或升级时，首次显示任务页会默认勾选为当前用户注册技能，可手动取消。
静默安装和命令行指定的任务设置不变。技能位于 ~/.agents/skills/errasynth。
支持技能和本机命令的助手可以通过 --discover 只读查找实例。无需修改 PATH 或 MCP 配置。
在安装目录打开 PowerShell，用 .\AgentBridge\ErraSynthBridge.exe --skill status 检查注册。
把 status 换成 install 或 remove 即可注册或移除。已有同名或用户修改过的文件会保留。
取消升级时的勾选不会移除旧技能。换账号卸载前请先在原账号执行 remove。
若新对话没有发现技能，重启宿主后重试。能否自动选择技能取决于宿主和模型。

在 AI 页面选择 CHAT IN ERRASYNTH 设置自己的 API，或选 EXTERNAL AGENT。
若外部助手能运行本机命令，点 COPY PROMPT，把提示和需求一起发给它。
重开插件后请重新复制。首次命令只读取当前实例，不会修改音色。
长期接入可在同一面板测试连接。复制 MCP 配置，把 errasynth 条目合并到
支持本地 stdio 的宿主中，重新连接。安装包内置 Python，无需单独安装。
只有能读取 WAV 的模型才建议启用实时录音。面板可以查看指南和导出技能。
安装程序不会修改第三方客户端的配置。

都装到哪了
----------
  以下仅适用于选中的组件。首次安装默认全选，升级时保留上次的选择。
  取消勾选会跳过本次更新，原来的文件仍保留。
  找不到 VST3 时，请核对宿主扫描目录。FL Studio 建议选择为所有用户安装。
  如两个目录都有同名插件，请检查宿主加载的版本。保持整个 .vst3 文件夹完整。

  独立版程序    这个目录（ErraSynth.exe）。请让整个目录保持在一起：
                它会在自己旁边找 Modules\ 目录。

  VST3 插件     取决于你选的安装模式所对应的 VST3 目录：
                  仅为我安装     ->  %LOCALAPPDATA%\Programs\Common\VST3\
                  为所有用户安装 ->  C:\Program Files\Common Files\VST3\
                ErraSynth.vst3 是一个「包目录」。请保持完整 —— 它需要自己的
                Contents\，而 Contents\x86_64-win\Modules\ 必须留在主程序
                旁边，否则出厂效果器会消失。

  VST2  本版不安装或更新 VST2，旧工程不会自动转换为 VST3。
        请保留旧插件的完整目录和扫描路径，不要先卸载旧版。

  MSVC 运行库     MSVCP140.dll、VCRUNTIME140.dll 和 VCRUNTIME140_1.dll 就放在
                每个主程序旁边 —— 已装格式各自带一份。请不要删：Windows 会
                从插件自己的目录加载它们，正因如此，即使这台机器从没装过
                Visual C++ 运行库，本版本也照样能用。它们不是垃圾文件，
                也不是残留。

首次启动会自动创建你的内容目录。

  %APPDATA%\ErraSynth\      机器状态：设置、日志。换一台机器的话，
                            这里没有任何值得保留的东西。

  Documents\ErraSynth\      你的内容。这是要备份的目录；
                            只有它会保存你自己做出来的东西。

    Presets\                你的预设库。递归扫描，所以子目录没问题，
                            并且会作为预设名的一部分显示。
    Wavetables\             波表。
    Modules\                你自己的 DSP 效果器，一个 <名字>.wasm 加一个
                            同名的 <名字>.json 放在旁边。出厂自带六个模块，
                            放在插件主程序旁边的 Modules\ 里；这里同名的
                            模块优先级更高。
    Agent\skills\           驱动内置 AI 的纯 .md 文件：你自己的技能和笔记。
                            用任何文本编辑器改都行；下一条消息就生效。
                            这个目录一开始是空的，这是有意的。
    Generated\              AI 为你生成的音频。它第一次写文件时创建。
    Skins\                  界面皮肤。

合成器为你读写的一切都只在这两个目录树里。

可选：SETUP > LIBRARY 可以指向你的 Serum 1 / Serum 2 / Vital 预设目录，
好让 AI 页能浏览并从中导入。

AI 页（自带密钥）：任何兼容 OpenAI 的接口都可以。在 AI 页填写
接口地址 / 模型 / API 密钥；密钥只留在你的机器上。AI 改动的一切
都会立即生效。


更新
----
建议沿用原安装范围，升级时核对组件和任务选择。
更换安装范围可能产生两份插件。请先检查宿主正在使用哪一份。

先关掉宿主，装完再在宿主里重新扫描 —— 和第一次安装后一样。

升级会保留个人库。按选择，可能会补充缺少的预设、皮肤或技能。
升级前请先备份个人库和设置。


卸载
----
请在 Windows 设置的“应用”中选择 ErraSynth 的当前版本。
请勿运行安装根目录遗留的 unins*.exe。旧卸载记录可能包含仍在使用的
独立程序、VST3 和旧 VST2。请保留旧 VST2 的完整目录及宿主扫描路径。
若找不到对应版本或有多个安装范围，请先核对产品、版本和安装范围。

卸载会移除程序和插件，并有意保留 Documents\ErraSynth 和
%APPDATA%\ErraSynth 不动 —— 那两个目录里装的是你的东西，不是我们的。
如果你确实想清掉，请自行删除。


许可
----
ErraSynth 是 GNU GPL 第 3 版下的自由软件。它内嵌 JUCE 8（AGPLv3），
并基于 vital 的一个分支（GPLv3）构建，另有 licences\ 里列出的字体和库。
详见：
  licences\GPLv3.txt      ErraSynth 自身
  licences\NOTICE.md      其余全部，逐组件列出
  SOURCE.md               本构建对应的源码从哪来

界面使用 Lato 常规和粗体，中文等缺少的字形由系统字体提供。
程序与插件内嵌的 Lato、Montserrat 使用 SIL 开放字体许可 1.1，
Droid Sans Mono 使用 Apache 许可 2.0。
署名及许可全文见 licences\NOTICE.md、licences\OFL-1.1.txt 和 licences\Apache-2.0.txt。

分发这个目录就意味着要一并分发那些许可 —— 请把 licences\ 目录留在原处。

在顶部 SKIN 菜单切换皮肤。若缺少 Mist、Porcelain 或 Graphite，可从安装目录的 Skins 文件夹复制缺少的皮肤到当前用户的 ErraSynth 皮肤目录。
