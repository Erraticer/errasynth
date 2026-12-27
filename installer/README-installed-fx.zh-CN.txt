ErraSynth FX — 已安装
====================

安装程序已经把文件都放到位了，不需要再手动拷贝任何东西。重启宿主、重新扫描
插件即可。

制作自己的效果器请打开 MODULES > FAUST GUIDE。先把整个 ModuleKit 文件夹
复制到文档目录，再打开 START_HERE.html 查看入门步骤。

这是效果器，不是合成器。合成器 ErraSynth 是另一个独立产品，有自己的安装程序和
自己的卸载条目。装或卸其中任何一个，都不会动另一个。

文件都放到了哪里
----------------
  以下仅适用于选中的组件。首次安装默认全选，升级时保留上次的选择。
  取消勾选会跳过本次更新，原来的文件仍保留。
  找不到 VST3 时，请核对宿主扫描目录。FL Studio 建议选择为所有用户安装。
  如两个目录都有同名插件，请检查宿主加载的版本。保持整个 .vst3 文件夹完整。

  独立版程序        就是本目录（ErraSynth FX.exe）。整个目录一起留着：
                    它会在自己旁边找 Modules\ 和 mascots\。

  VST3 插件         取决于你选的安装模式：
                      只为我安装（当前用户）   ->  %LOCALAPPDATA%\Programs\Common\VST3\
                      为所有用户安装           ->  C:\Program Files\Common Files\VST3\
                    "ErraSynth FX.vst3" 是一个 bundle *目录*，必须整体保留 ——
                    它需要自己的 Contents\，而 Contents\x86_64-win\Modules\ 必须
                    待在二进制旁边，否则出厂模块会消失。

  VST2  本版不安装或更新 VST2，旧工程不会自动转换为 VST3。
        请保留旧插件的完整目录和扫描路径，不要先卸载旧版。

  MSVC 运行库       MSVCP140.dll、VCRUNTIME140.dll、VCRUNTIME140_1.dll 就在每个
                    二进制旁边，已装格式各自带一份。

四个页面分别是什么
------------------
  FX        效果链 —— 与合成器的 FX 页是同样十个效果器，链条顺序由你决定：
            压缩、滤波、失真、移相、合唱、镶边、延迟、混响、EQ、移频。
            每一个都有自己的开关。
  MODULES   六个出厂效果模块，包括 Tidefold 和 Tide Teeth，也可加载自制 WASM 模块。
            个人库中的同名模块和面板优先。
  MATRIX    调制源，以及它们到效果参数的走线 —— 静态效果变成会动的效果，靠的
            就是这一页。
  PRESETS   预设浏览器。Sessions 预设包仅随合成器安装。
            FX 与合成器共用内容库，默认预设目录为 Documents\ErraSynth\Presets\。

它没有 TRANSCRIBE 页（那是把音频分析成音符的功能，属于音源侧的活），所以这个
安装包里不带 ONNX 运行库和模型文件 —— 这也是它比合成器那个包小的原因。

你自己的文件
------------
安装目录里没有你的任何东西，那个目录只放程序。第一次加载时会自动创建内容目录：

  %APPDATA%\ErraSynth\      机器状态：设置、日志。换机器时这里没有值得带走的
                            东西。

  Documents\ErraSynth\      你的内容 —— 如果你也装了合成器，这个目录是共用的。
                            Presets\、Wavetables\、Modules\、Mascots\、Skins\、
                            Agent\skills\、Generated\。

卸载或重装本产品，永远不会碰这两个目录。

升级
----
直接跑新版本的安装程序覆盖旧的，让它替换文件即可。不要先卸载再安装 —— 没有
这个步骤。跑之前先关掉宿主，否则 Windows 不会松开正在加载的插件。装完在宿主里
重新扫描。

卸载
----
请在 Windows 设置的“应用”中选择 ErraSynth FX 的当前版本。
请勿运行安装根目录遗留的 unins*.exe。旧卸载记录可能包含仍在使用的
独立程序、VST3 和旧 VST2。请保留旧 VST2 的完整目录及宿主扫描路径。
若找不到对应版本或有多个安装范围，请先核对产品、版本和安装范围。

"卸载 ErraSynth FX" 会删除程序和它装的插件，不会碰 Documents\ErraSynth、
%APPDATA%\ErraSynth，也不会碰合成器。

授权
----
ErraSynth FX 是 GNU GPL 第 3 版下的自由软件。它内嵌 JUCE 8（AGPLv3），并建立在
vital 的一个分支（GPLv3）之上，另含 licences\ 里列出的字体与库。详见：
  licences\GPLv3.txt      ErraSynth 本体
  licences\NOTICE.md      其余全部，按组件列出
  SOURCE.md               这个具体构建对应的源码从哪里取
分发本目录就等于要连同这些授权文本一起分发 —— licences\ 目录请留在原处。

在顶部 SKIN 菜单切换皮肤。若缺少 Mist、Porcelain 或 Graphite，可从安装目录的 Skins 文件夹复制缺少的皮肤到当前用户的 ErraSynth 皮肤目录。
