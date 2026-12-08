#pragma once

// ============================================================================
//  Facts - the one line the startup card shows under "DID YOU KNOW".
//
//  Why a file and not a string table
//  --------------------------------
//  A fact is editorial: it changes on its own schedule, it is the one piece of
//  copy in this build that is meant to be *read* rather than used, and the person
//  who wants to change it should not need a compiler. So the list is a text file
//  beside settings.json - one fact per line, `#` starts a comment - and the
//  built-in table below is only the fallback for a machine where that file has
//  never been written.
//
//  The file is seeded on first sight rather than left for the user to discover:
//  a feature nobody can find is a feature that does not exist, and "the file that
//  is there" is the difference between "you can edit this" and "there is a file
//  somewhere, apparently". Deleting a line you do not want is the documented way
//  to edit it; deleting the file itself just brings the seeded copy back.
//
//  Nothing here is compiled into the preset or the document: a fact is about the
//  product, not about the patch.
// ============================================================================

#include <juce_core/juce_core.h>

#include "UiSettings.h"

namespace osui
{
namespace facts
{
    //  Two languages, two files: `facts.txt` is the English pool, `facts.zh.txt`
    //  the Chinese one. The split is deliberate - the settings switch picks a
    //  language, and the user edits the file of the language they read. The
    //  English name predates the switch and is left alone, so an existing
    //  facts.txt keeps working untouched.
    inline juce::String fileNameFor (const juce::String& lang)
    {
        return lang == "zh" ? juce::String ("facts.zh.txt") : juce::String ("facts.txt");
    }

    inline juce::File file (const juce::String& lang = "en")
    {
        return UiSettings::folder().getChildFile (fileNameFor (lang));
    }

    //  Stock JUCE's String(const char*) used to read bytes above 0x7f as
    //  Latin-1 - one byte, one code point (measured 2026-12-06: the seeded zh
    //  pool came out double-encoded, c3a4-style, while operator<< paths were
    //  clean, because operator+= wraps literals in CharPointer_UTF8 and this
    //  constructor did not). The JUCE fork now decodes non-ASCII as UTF-8 at
    //  the constructor, so this helper is belt and braces - kept explicit at
    //  the one place Chinese copy is defined, so the pool does not silently
    //  depend on the fork's behaviour.
    inline juce::String utf8 (const char* s) { return juce::String::fromUTF8 (s); }

    /** What a machine with no facts file shows. Three pools, and the order is
        the order a reader meets them: this build, the wider music-software
        world, then audio and DSP general knowledge.

        Product facts open with "in ErraSynth" on purpose. A card shows one
        sentence with no heading above it, so a sentence read cold has to say
        whose product it is talking about - and it has to stay true of this
        build as it ships, no roadmap and no maybe, because a card that says
        something untrue is worse than no card at all.

        Industry facts are history of the wider world; each was checked against
        a public source when it was written (docs/FACTS_AUTHORING.md §8.3), and
        a dated one (a fiscal year, a release year) stays true as history even
        when newer numbers exist.

        Science facts are the physics under the instrument - no product claim,
        no company, true of any synthesiser. They exist because a reader who
        knows why aliasing folds back reads the rest of the card differently.

        The Chinese pool is a faithful retelling of the English one, written for
        the card's width rather than translated word for word. Keep a line to
        about two lines' worth of glyphs; a longer one is clipped rather than
        shrunk (see StartupCard::paint).
    */
    inline juce::StringArray builtIn (const juce::String& lang = "en")
    {
        if (lang == "zh")
            return juce::StringArray {
                // -- 本构建（每条都以「在 ErraSynth 里」开口）----------------
                utf8 ("在 ErraSynth 里，852 个控制项都能按名字从控制口调用，整套 patch 可以不碰界面搭出来：建振荡器、连矩阵、存预设都是控制口的活，名字不认界面位置，没打开的面板照样调得到。脚本、AI 页和外部工具用的是同一套名字。"),
                utf8 ("在 ErraSynth 里，Serum 1 和 Serum 2 的预设可以直接导入；两代容器都没加密，映射来自开源的 serum2vital。进来的是参数树不是采样，所以每个旋钮都还能接着拧，容器没加密，解出来就是一张能看的参数表。"),
                utf8 ("在 ErraSynth 里，波表存成 .errawt，一个逐帧的容器；浏览器也读 .vitaltable 和 .wav，三种格式进来后走同一个波表引擎，所以换格式不用担心音色跟着变样。自家格式存帧序列，导入别人的表时先转成帧再扫。"),
                utf8 ("在 ErraSynth 里，界面按 1060×701 逻辑像素排版，缩放五档（75% 到 200%）。缩放改的是整幅画布而不是重排布局，所以两头的控件关系一模一样，只有像素多寡，把窗口放到 4K 上就调 200%，回到笔记本就是 75%。"),
                utf8 ("在 ErraSynth 里，两个滤波器没有串/并联开关。信号走法由调制矩阵决定：要串联就把第一级的输出写进第二级的输入，要并联就让两路各走各的混音；走法跟着 patch 一起存，同一个滤波器既能当第二级也能单独一路。"),
                utf8 ("在 ErraSynth 里，底部键盘直接驱动引擎、不经过宿主，所以在没有键盘的宿主里也能弹。它走的是和 MIDI 输入同一条 note 通路，力度和滑音一样响应，宿主没有虚拟键盘时这是唯一能把音弹出来的地方。"),
                utf8 ("在 ErraSynth 里，吉祥物 Bobo 和 Pip 都是磁盘上的图片文件夹；加第三个角色只需加一个文件夹，不用改代码、也不用等新版本，图片换了下次启动就换人，不用碰 C++ 也不用重新编译，社区自己也能加角色。"),
                utf8 ("在 ErraSynth 里，Glide 默认关闭（portamento time 为 -10）；force 关闭时，只在按住第一个键期间滑音。这个参数是 log2 秒刻度，每加 1 时值翻倍，-10 到 -9 就是 1 毫秒到 2 毫秒，推满一格滑音更长。"),
                utf8 ("在 ErraSynth 里，AI 页要用键盘必须先获得许可，开关在 SETTINGS；关掉后它仍能读 patch，只是不发声。许可管的是能不能按键，读参数和改参数从来不受它限制，可以先让它分析，再决定要不要放开键盘。"),
                utf8 ("在 ErraSynth 里，目前只发布 Windows 版；macOS 能编译但不发布，Linux 未测试。所以落点只有 exe、VST3 和 VST 三种，没有 AU，也没有 Linux 的 .so，换平台不是移植一句话的事，宿主都得单独验。"),
                utf8 ("在 ErraSynth 里，控制口对每个参数名接受三种拼写；拼错时返回 did you mean 提示，而不是空响应。下划线、空格和大小写都会被折掉，cut off 和 cut_off 是同一个名字，折完撞名时宁可报错也不猜。"),
                utf8 ("在 ErraSynth 里，滚轮在连续参数上走 1%、在整数参数上走一格，所以 TRANSPOSE 能停在中间值、做出微分音。拖拽是粗调，滚轮留给最后一位，停在半音之间，音高就不是十二平均律了，需要纯律时这是唯一能落地的旋钮。"),
                utf8 ("在 ErraSynth 里，Standalone 启动时不会自动打开 MIDI 输入，要到 SETTINGS 里选一个；这是故意的，机器上插着好几个控制器时，自动挑一个常常挑错，它会随插拔顺序变，你以为在弹 A 其实在弹 B。"),
                utf8 ("在 ErraSynth 里，MPE 开启时弯音 ±48 半音、关闭时 ±2；开关在 SYSTEM 卡片，范围旋钮在 TUNING 卡片，范围可以在 1 到 96 之间调，每音控制再乘上它才是实际音高，滑音和颤音都在这范围里算。"),
                utf8 ("在 ErraSynth 里，导入失败时撤销箭头旁会显示 FAILED 或 PARTIAL，点它能看缺哪个采样；FAILED 是一条都没进来，PARTIAL 是进来了一部分，已经进来的照样能用，补上缺的文件重来一次就行。"),
                utf8 ("在 ErraSynth 里，二进制里没有 Xfer 的代码：Serum 映射来自开源 serum2vital，引擎是 vital 的 GPLv3 fork，所以这个 build 可以公开源码，也敢把它公开；GPL 的边界因此说得清，哪些是自己的、哪些是 fork 来的。"),
                // -- 更大的音乐软件世界 ------------------------------------
                utf8 ("FL Studio 的厂商 2025 财年只靠 5 名全职员工做出 4671.6 万欧元收入、3044.1 万净利——终身免费更新是商业自杀的说法早就过时了。只要研发人数压得住，卖一次用一辈子并不等于破产。"),
                utf8 ("Cubase 15 内置的 Omnivocal 与 VX-beta 同出一门雅马哈歌声合成技术——后者是随 VOCALOID6 免费附赠的实时 VST3 插件。宿主里那个会唱的和声，和 VOCALOID 是同一条技术线的两种用法。"),
                utf8 ("Live 里的字体叫 Ableton Sans，专有字体，Push 2 上首发、Live 10 起进软件。而 Ableton 官网几乎整站用的是 Futura PT。自家硬件先有、软件后补，是这家公司的老习惯：先做实物，再把它的语言搬进屏幕。"),
                utf8 ("2021 年 Ableton 拒绝了 Diplo、Scooter Braun 和 Joshua Kushner 的投资，坚持自己持有自己。Diplo 的评语：非常无政府，非常朋克。这三个名字在音乐产业里都带着资源，拒绝等于自己押注。"),
                utf8 ("Auto-Tune 源于午餐桌上的一句玩笑。发明人用地震信号处理找石油近 20 年；1997 年起，同一套数学开始找音准——找油和找音准在数学上是同一件事，都是从含噪信号里估周期，只是把地下几千米换成了人声几十毫秒。"),
                utf8 ("FL Studio 2003 年前叫 FruityLoops，因为 Kellogg's 拿 Froot Loops 麦片挑战商标。改名反而带来了旧名字从没有过的正经名声：同一套代码，换个名字就被请进了录音棚，而不是只待在卧室里。"),
                utf8 ("Bitwig 2009 年由四位前 Ableton 员工在柏林创立。Studio 1.0 等到 2014 年——2022 年还和 u-he 一起写了开源插件格式 CLAP。五年才发 1.0，说明这几年在重画底层而不是重画面；CLAP 是把这份底层开放给所有宿主。"),
                utf8 ("斯坦福最赚钱的专利出自音乐学院：FM 合成，70 年代独家授权给 Yamaha，版税超过 2000 万美元，养出了 DX7。到期之前它是雅马哈独家；这条线的起点，是一个作曲教授想用两个正弦造出铜管和钟。"),
                utf8 ("MIDI 的第一次公开测试在 1983 年 1 月的 NAMM，一台 Prophet 600 连一台 Roland Jupiter-6。三十年后，两位发明人同获技术格莱美。两个不同厂牌的合成器用一根线对上话，在 1983 年比现在听起来重要得多。"),
                utf8 ("VST 规范 1996 年随 Cubase 3.02 首发，当时只能做效果；到 1999 年 VST 2.0 才收 MIDI，乐器插件从此才有。今天在 DAW 里挂一台合成器，就是从那一版开始的；之前软件乐器只能独立跑，或者靠 ReWire 这样的旁路接进来。"),
                utf8 ("Roland TR-808 于 1980 年上市、标价 1195 美元，只造了约 1.2 万台就在 1983 年停产——因为听着不像真鼓。二手价一度跌破 100 美元，后来成了嘻哈的底色。它不像真鼓，恰恰因为那面鼓皮是算出来的，不是敲出来的。"),
                utf8 ("Xfer 的 Serum 于 2014 年发布；六年后 Vital 把完整合成引擎放进免费档位，Serum 2 的多引擎重做则等到 2025 年。这十二年里界面几乎没变，变的是引擎数量；Vital 开源之后，这套引擎才开始出现在别人的产品里。"),
                // -- 音频与 DSP 常识 ---------------------------------------
                utf8 ("采样率必须高于信号里最高频率的两倍，否则高频会折回低频，这叫混叠。44.1 kHz 把上限放在 22.05 kHz，刚好盖住人耳；96 kHz 把上限抬到 48 kHz，是为了让抗混叠滤波器有个缓坡可走。"),
                utf8 ("分贝是对数刻度：+6 dB 约是电压翻倍，+20 dB 是十倍；人耳觉得「响一倍」要 +10 dB。所以功放功率翻倍只多 3 dB，听着几乎没变；两个音箱灵敏度差 3 dB，功率就得翻倍才补回来。"),
                utf8 ("16 bit 音频有 65536 个电平，理论信噪比约 96 dB；24 bit 约 144 dB——每多 1 bit 多 6 dB。96 dB 是按满刻度正弦算的，实际录音留 20 dB 余量，可用动态只剩 76 dB，所以 24 bit 买的是余量，不是更好听。"),
                utf8 ("抖动（dither）是故意加一点噪声：让量化误差变成不相关的噪声，而不是跟信号纠缠的失真，低电平处最容易听出差别。代价是底噪抬了一点，换来的是淡出到静音时不「沙沙」地卡在某个电平上。"),
                utf8 ("滤波器斜率 12 dB/oct 是二阶、24 dB/oct 是四阶，意思是过了截止点每低一个八度再降这么多。斜率越陡切得越干净、相位旋转也越多，所以砖墙响应会在时域振铃，鼓点上最容易听出来。"),
                utf8 ("共振来自滤波器在截止频率附近抬高能量；反馈拉满时它会自激，滤波器本身变成一个正弦振荡器。自激的频率就是截止频率，所以它不需要振荡器模块，扫截止就是在扫音高。"),
                utf8 ("DX7 上标着 FM 的其实是相位调制（PM）。相位调制不改变载波的平均频率，所以音高比真调频更稳。调制指数越大边带越宽、音色越亮，基频却不动——算子既能当载波也能当调制器。"),
                utf8 ("波表就是若干帧单周期波形加帧间插值；播放速率与音高解耦，所以同一套波形能在任意音高上演奏。帧位置另由一个调制源推动，扫波表听到的是波形在变形，不是音高在变。"),
                utf8 ("锯齿波的谐波按 1/n 衰减，方波只有奇次谐波，三角波按 1/n² 且符号交替——音色差异就是谐波配比。衰减越快听起来越「圆」，缺偶次谐波听起来中空，像单簧管；判断明暗就是听衰减快慢。"),
                utf8 ("单个振荡器的相位听不出来，但两个同频振荡器相位相反会互相抵消；很多「声音变薄」的问题就出在这里。所以 unison 的 detune 要够大，或者给每个声部一个随机初始相位，让它们错开。"),
                utf8 ("96 kHz 多出来的带宽主要留给处理链和抗混叠滤波，人耳的听音上限仍在 20 kHz 附近。真实用途是给后续处理留余量：失真和压缩都会产生新的高频，采样率高才不至于让它们折回来。"),
                utf8 ("相加合成与减法合成是同一套谐波的两个方向：一个从谐波搭出波形，一个从复杂波形里筛掉谐波。加法能精确控制每根谐波的相位和包络，代价是算力；减法用滤波器一次改一整片，便宜得多。"),
                utf8 ("混叠也可以当音色用：故意欠采样的数字波形会产生非谐波分量，八十年代的「数码味」不少是这么来的。这类声音不稳、不和谐，正好拿来做打击和音效，DX7 的非整数比算法也走这条路。"),
                utf8 ("过采样是合成器内部的保险：振荡器和失真跑在 2x/4x 采样率上，出口再降回宿主采样率，把混叠推到听不见的位置。代价是 CPU，而且降采样那级滤波器要够陡，否则混叠只是换了个地方出现。"),
                utf8 ("44.1 kHz 不是算出来的，是从录像机借来的：PAL 制式每秒 50 场、每场 294 行、每行 3 个采样，乘起来正好 44100；NTSC 的 245×60×3 落在同一个数上，所以同一条母带能在两种制式的机器上跑，CD 后来直接沿用了它。"),
                utf8 ("FFT 的频率分辨率等于采样率除以点数，也等于窗长的倒数：48 kHz 下 1024 点只能分辨 46.9 Hz，低频几个音会糊成一片；想看清单个低音只能加长窗，代价是时间上更模糊。所以频谱仪上低频总比高频粗。"),
                utf8 ("缓冲 256 个采样在 48 kHz 下就是 5.3 ms 延迟；声音在空气里 1 ms 走 34 cm，所以调缓冲其实是在调「你离音箱多远」——演出时它决定你能不能跟着自己的声音弹。录音时对着监控弹，同一个延迟照样影响手感。"),
                utf8 ("人耳在 2 到 5 kHz 最灵敏、低频和高频两端都迟钝，所以同样的声压级，中高频听着更响；等响曲线把「每个频段要多响才一样响」画成一张图，小音量下低频要额外抬很多。这就是小音量听歌总觉得没低音的原因。"),
                utf8 ("一个响的声音会盖住频率邻近、电平更低的成分，离得越远盖得越少；MP3 和 AAC 删掉的正是这些听不见的部分，所以能把文件压到十分之一，混音里「被埋掉」的乐器也是同一回事。把乐器错开频段，通常比调音量更有效。"),
                utf8 ("三个 dB 各量各的：dBFS 是离满刻度还剩多少余量，过 0 就削波；LUFS 是整段节目的人耳响度，流媒体按它做统一；dB SPL 是空气压力，监听大约在 97 dB 上下。它们之间不能直接换算。换算之前得先问清是哪一把尺。"),
                utf8 ("正弦波的峰值比 RMS 高 3 dB，方波两者相等，三角波差 4.8 dB；所以同样的 RMS 并不一样响，而 RMS 相同的两段素材峰值可能差很远——限制器盯的是峰值，耳朵听的是 RMS。所以削波表和响度表要分开看。"),
                utf8 ("两路完全相同的信号相加是 +6 dB，互不相关的噪声相加只有 +3 dB：电压相加得 6 dB，功率相加得 3 dB；所以两层完全一样的音色只是变响，两层略有差别的音色才变厚。unison 的 detune 就是这个道理。"),
                utf8 ("白噪声每个频率上的能量相同，粉噪声每倍频程降 3 dB，棕噪声降 6 dB；能量分布不同，听感也不同，所以粉噪更像雨、常用来试电平，白噪更像嘶声、常用来扫频响。棕噪声介于两者之间，更像远处的瀑布。"),
                utf8 ("同一信号延迟几毫秒再混回来，会在 1/延迟 的整数倍上出现峰和谷，频响像梳子；延迟越短梳齿越宽，几毫秒的梳状就是「金属感」的来源，更短且被调制的延迟就是 flanger。flanger 和梳状滤波其实是同一个东西。"),
                utf8 ("RT60 是声音衰减 60 dB 所需的时间，也是混响插件上 decay 旋钮的真身：大教堂能到 8 秒以上，小房间不到 0.3 秒；选 60 dB 只是因为它正好相当于能量降到千分之一。房间越大、吸音越少，这个数就越大。"),
                utf8 ("线性相位滤波器对所有频率延迟相同、相位不失真，代价是冲激响应左右对称，声音到来之前就开始预振铃；低频切得越狠预振铃越长，所以母带上的陡峭低切常改用最小相位。预振铃在鼓点上最容易听出来。"),
                utf8 ("线性插值本身就是个低通，高频按 sinc² 掉下去，所以只用线性插值的波表听上去发闷；sinc 插值才接近理论重建，代价是每个采样要算一整排系数，多数合成器落在两者之间。越接近 sinc，高频越保得住。"),
                utf8 ("谐波失真在基频的整数倍上加能量，单个音就能产生，听感是「变亮」；互调失真在和频与差频上加，必须两个音一起过非线性，听感是「糊」——所以失真器弹单音和弹和弦像两台机器。这也是失真单块弹和弦要减音的原因。"),
                utf8 ("对称的软削波（比如 tanh）只产生奇次谐波，听感偏方、偏硬；想要偶次谐波，曲线得上下不对称，很多「胆味」就是这么加的；而硬削波产生的是一整片高次谐波，所以更脏。差别在谐波落在哪，不在谐波有多少。"),
                utf8 ("任何周期波形都能拆成一堆正弦，每根正弦是一根谐波、频率是基频的整数倍；正弦本身是唯一没有谐波的波形，所以音色说到底就是谐波的配比，滤波做的就是改这个配比。这也是减法合成能力的来源。"),
                utf8 ("方波在 50% 占空比时只有奇次谐波；把脉宽推离中点，偶次谐波才出现、谐波包络整体变宽；所以扫 PWM 时听到的不是音量变化，而是谐波结构在移动。占空比回到 50%，偶次谐波又消失，扫一遍听感是「空—满—空」。"),
                utf8 ("环形调制是两个信号相乘，输出只有和频与差频，两个原频率都消失；频率比不和谐时结果也不和谐，所以听感金属、像钟——这也是它做不出「正常的」音色的原因。两个输入换成噪声，输出就是一片金属噪声。"),
                utf8 ("颤音（vibrato）调的是频率，会在基音两侧生出间隔等于调制率的边带；震音（tremolo）调的是振幅，只改音量不改音高。中文常把两者混叫，英文也常混，看旋钮名字才准。颤音改音高、震音改音量，混了会做错效果。"),
                utf8 ("纯律的五度是 702 音分（3:2 的频率比），十二平均律把它压到 700；每个五度匀出 2 音分，十二个五度绕回来正好是八度，转调才自由——代价是和弦不再像纯律那样「锁死」。所以平均律的三度比纯律宽，听着没那么甜。"),
                // -- DAW 内部：格式、延迟、离线渲染 ---------------------------
                utf8 ("VST3、AU、AAX 是三家的规矩：VST3 属 Steinberg，2008 年；AU 是苹果 2002 年随 OS X 10.2 进系统的；AAX 是 Avid 2011 年为 64 位 Pro Tools 造的。厂商只好同时发三份——Logic 吃 AU，Pro Tools 吃 AAX。"),
                utf8 ("插件都得报自己延迟多少采样，宿主把一条链上的延迟加起来，再给别的轨道垫上同样长，轨与轨才齐。Pro Tools 的补偿上限是 16383 个采样，48 kHz 下约 341 ms，早年 TDM 只有 4096。链子长过这个数就错位。"),
                utf8 ("Windows 早年做不了软音源：音频得先过系统混音器，延迟几百毫秒，按下到出声要等半拍。Steinberg 1997 年搞 ASIO，让宿主绕开混音器自己跟驱动说话，压到几毫秒。Mac 的 Core Audio 一开始就低延迟，没这段黑历史。"),
                utf8 ("混音总线上推过头不会削顶，因为 32 位浮点里 24 位是尾数、8 位是指数，动态范围远超 0 dBFS。代价落在出口：声卡还是定点，超出的部分一到那儿就硬切。浮点救的是中间那几十级，出口那一关不归它管。"),
                utf8 ("44.1 kHz 和 48 kHz 的比是 160:147，除不尽，互转时每个采样都得重新插值算一遍，靠多相滤波器。整数倍就省事：44.1 到 88.2 只是补零再滤一次。所以两种采样率的工程混在一起，会多出一层你看不见的损耗。"),
                utf8 ("流媒体不看你的表推多高，只看整段的平均响度：Spotify 和 YouTube 一律拉到 -14 LUFS，Apple Music 拉到 -16，EBU R128 2010 年给广播定的是 -23。把母带硬推到 -9 只是白推，平台照压不误，压掉的是你自己那点动态。"),
                utf8 ("表上停在 0 dBFS，不等于波形就到顶了：采样点之间连出来的曲线还能更高，转成 MP3 之后更明显，于是有了真峰值这个指标，拿 4 倍过采样去估。母带留 -1 dBTP，那 1 dB 是留给编码器的余量。"),
                utf8 ("MIDI 时钟每四分音符发 24 个脉冲，这数是抄 DIN sync 的：Roland 当年用 24，Korg 用 48，最后 24 赢了。120 BPM 下一个脉冲 20.8 ms，靠它排细微的律动不够用，宿主内部干脆改用采样级时间戳，MIDI 时钟只留给硬件。"),
                utf8 ("导出（bounce、freeze）不走实时时钟，能快几十倍，一张专辑几分钟就冻完。但有些东西它等不了：硬件插入要真实走一遍 AD/DA，带随机或反馈的插件离线跑出来和实时不一样。离线渲染和实时导出不能当同一个结果用。"),
                utf8 ("老格式的插件按音频块收参数：一块 256 采样，48 kHz 下是 5.3 ms 才动一次，扫滤波器时声音是一级一级跳下去的。VST3 才把参数改到采样级、还带斜坡。同一个滤波器换了格式听着更顺，原因就在这。"),
                utf8 ("量化是把音符吸到最近的格点，1/16 的格子是四分之一个拍。三连音不在格子里，它把一个拍劈成三份，落点 66.7%。swing 反过来，把后半拍往后推，常见 54% 到 58%，推过头就听着像三连音了。"),
                utf8 ("宿主启动时要扫一遍插件目录，每颗都得真的实例化一次才知道它有哪些参数。一颗写坏的插件能把整轮扫描挂住，所以现在都扔进独立进程里去扫，崩也只崩那一颗。装完在宿主里找不到，先查路径，多半不是插件本身的事。"),
                utf8 ("Pro Tools 的前身是 1989 年 1 月的 Sound Tools：Mac 上两轨，靠一张只焊了一颗摩托罗拉 56001 的卡做均衡、淡变和变速，广告词是「第一个不用磁带的录音室」。四轨的 Pro Tools 要到 1991 年 6 月，卖 6000 美元。"),
                utf8 ("Live 1.0 在 2001 年 10 月 30 日发布，只会干一件事：触发音频 loop，连 MIDI 都不收，要等到 2004 年的 Live 4。Session 和 Arrangement 两个视图第一版就在，二十来年过去骨架没换，改的全是细节。"),
                utf8 ("REAPER 的作者 Justin Frankel 就是写 Winamp 和 Gnutella 的那个人。Cockos 2004 年成立，2005 年 12 月首发，安装包十几 MB，试用给满 60 天而不是砍功能，后来还做到了 Linux 上，也没加密狗。"),
                utf8 ("Ableton 2016 年随 Live 9.6 放出 Link，做法反常：不设主时钟，也不走 MIDI。局域网里各设备自己算拍点和相位，谁按播放都行，改速度全体跟着，掉一台不影响别人。SDK 免费，一堆别的 App 也就接上了。"),
            };

        return juce::StringArray {
            // -- this build (every line opens with "In ErraSynth") -------------
            "In ErraSynth, all 852 controls can be called by name over the control port - a whole "
            "patch can be built without touching the window. A name does not know where its panel is, "
            "so a closed panel still answers.",
            "In ErraSynth, Serum 1 and Serum 2 presets import directly; neither container is "
            "encrypted and the mapping comes from the serum2vital project. What arrives is a "
            "parameter tree, not audio, so every knob still turns.",
            "In ErraSynth, wavetables are stored as .errawt, a frame-by-frame container. The browser "
            "also reads .vitaltable and .wav, and all three end up in the same engine, so the format "
            "does not change the sound you hear.",
            "In ErraSynth, the window is laid out at 1060 x 701 logical pixels and scales in five "
            "steps from 75% to 200%. Scaling redraws the whole canvas rather than reflowing it, so "
            "the layout holds at either end of the range.",
            "In ErraSynth, the two filters have no series/parallel switch. Routing belongs to the "
            "modulation matrix: to chain them, feed one filter's output into the next, and the "
            "routing is saved with the patch.",
            "In ErraSynth, the keyboard at the bottom drives the engine directly rather than the "
            "host, which is why it works in a host with no keyboard. It travels the same note path as "
            "MIDI in, velocity and glide included.",
            "In ErraSynth, Bobo and Pip are both folders of pictures on disk, so a third character is "
            "a new folder - no code change, no new release. Replace the pictures and the character "
            "changes on the next launch.",
            "In ErraSynth, Glide is off by default (portamento time -10); with force off it slides "
            "only while the first key is held. The value is a log2 scale in seconds, so each step "
            "doubles the time: -10 is one millisecond.",
            "In ErraSynth, the AI page needs permission before it can press keys; the switch is in "
            "SETTINGS. Off, it can still read and change the patch - permission covers playing, and "
            "nothing else.",
            "In ErraSynth, this build ships for Windows only; macOS compiles but is not published, "
            "and Linux is untested. So there are three artefacts - exe, VST3, VST - and no AU, and no "
            "Linux build at all.",
            "In ErraSynth, the control port accepts three spellings of every name and answers a wrong "
            "one with a did-you-mean hint. Underscores, spaces and case are folded away, and a fold "
            "that collides is refused.",
            "In ErraSynth, the wheel steps 1% on a continuous knob and one detent on an integer one, "
            "so TRANSPOSE can stop between semitones. Drag for the coarse move, wheel for the last "
            "digit.",
            "In ErraSynth, Standalone does not open a MIDI input on its own; pick one in SETTINGS. "
            "That is deliberate - with several controllers plugged in, choosing one for you would "
            "often choose the wrong one.",
            "In ErraSynth, MPE bends +/-48 semitones when on and +/-2 when off; the switch is on "
            "SYSTEM and the range knob on TUNING, adjustable from 1 to 96, and per-note control "
            "multiplies by it.",
            "In ErraSynth, a failed import lights FAILED or PARTIAL beside the undo arrows; click it "
            "to see which sample was missing. FAILED means none came in, PARTIAL means some did, and "
            "those still work.",
            "In ErraSynth, no Xfer code is in the binary: the Serum mapping is the open-source "
            "serum2vital project and the engine is a GPLv3 fork of vital, which is why this build can "
            "ship its source.",
            // -- the wider music-software world ---------------------------------
            "FL Studio's maker closed FY2025 with 5 full-time employees, EUR 46.7m revenue and EUR "
            "30.4m after tax - the 'lifetime free updates are suicide' era is long over. Small "
            "headcount is what makes it work.",
            "Omnivocal inside Cubase 15 runs on the same Yamaha singing-synthesis lineage as VX-beta, "
            "the real-time VST3 vocal plugin bundled free with VOCALOID6. The voice in your host is "
            "that same line, used twice.",
            "The font inside Live is Ableton Sans, a proprietary face that debuted on Push 2 and "
            "reached the software with Live 10; Ableton's site is set almost entirely in Futura PT. "
            "Hardware first, software after.",
            "In 2021 Ableton turned down investment from Diplo, Scooter Braun and Joshua Kushner to "
            "keep owning itself. Diplo's verdict: 'very anarchic and punk'. Refusing them was a bet "
            "on itself.",
            "Auto-Tune started as a lunch-table joke. Its inventor spent nearly 20 years using "
            "seismic processing to find oil; in 1997 the same math started finding pitch. Both "
            "estimate a period inside noise.",
            "FL Studio was FruityLoops until 2003, when Kellogg's challenged the name over its Froot "
            "Loops cereal. The rename is credited with credibility the fruity one never had.",
            "Bitwig was founded in 2009 by four ex-Ableton people; 1.0 took until 2014, and in 2022 "
            "the same shop co-authored the open-source CLAP format with u-he. Five years means "
            "rewriting the floor, not the paint.",
            "Stanford's most lucrative patent came out of the music department: FM synthesis, "
            "licensed to Yamaha in the 70s, earning over $20m and powering the DX7. It began as a "
            "composer wanting brass from two sines.",
            "MIDI's first public test ran between a Prophet 600 and a Roland Jupiter-6 at NAMM, "
            "January 1983; thirty years later both inventors shared a Technical Grammy. Two rivals "
            "agreeing on one cable mattered then.",
            "The VST spec shipped with Cubase 3.02 in 1996 and could only process audio; MIDI arrived "
            "with VST 2.0 in 1999, when instrument plugins became possible. Before that they ran "
            "alone, or came in by a side door.",
            "The Roland TR-808 listed at $1,195 in 1980, sold about 12,000 units and was dropped in "
            "1983 for sounding unlike a drum kit; secondhand they fell below $100, then hip-hop made "
            "them everything.",
            "Xfer's Serum shipped in 2014; six years later Vital put a full engine on a free tier, "
            "and Serum 2's rebuild answered in 2025. Vital went open source, and that engine began "
            "appearing in other people's products.",
            // -- audio and DSP general knowledge ---------------------------------
            "A sample rate must be more than twice the highest frequency present, or the top of the "
            "band folds back as aliasing. 44.1 kHz caps it at 22.05 kHz; 96 kHz lifts the limit to 48 "
            "kHz so the anti-alias filter has room.",
            "Decibels are a log scale: +6 dB is about double the voltage and +20 dB ten times, while "
            "the ear needs about +10 dB to hear twice as loud - so doubling an amp's power buys 3 dB "
            "that barely registers.",
            "16-bit audio has 65,536 levels and about 96 dB of theoretical signal-to-noise, 24-bit "
            "about 144 dB - 6 dB per extra bit. That 96 dB assumes a full-scale sine; leave 20 dB of "
            "headroom and 76 dB is what is left.",
            "Dither adds a little noise on purpose so quantization error becomes unrelated hiss "
            "instead of distortion tied to the signal. The floor rises slightly, and a fade stops "
            "gritting to a halt on one level.",
            "Filter slope: 12 dB/oct is second order, 24 dB/oct fourth - each octave below the cutoff "
            "falls by that much more. Steeper cuts cleaner but rotates phase more, and a brick wall "
            "rings.",
            "Resonance is the filter lifting energy around its cutoff; wound up, the feedback "
            "self-oscillates and the filter becomes a sine oscillator. The peak follows the cutoff, "
            "so sweeping it sounds like singing.",
            "What the DX7 calls FM is really phase modulation. PM leaves the carrier's average "
            "frequency alone, so the pitch holds steadier than true FM. A bigger index widens the "
            "sidebands without moving the fundamental.",
            "A wavetable is single-cycle frames plus interpolation between them. Playback rate is "
            "decoupled from pitch, so one table plays any note; a modulator moves the frame, so a "
            "sweep warps the shape, not the note.",
            "A sawtooth's harmonics fall as 1/n, a square has only odd ones, a triangle as 1/n "
            "squared with alternating sign. Timbre is that recipe; fast decay reads round, a missing "
            "even series reads hollow.",
            "Phase is inaudible on one oscillator, but two at the same frequency in opposite phase "
            "cancel - many thin patches start here. Hence unison wants enough detune, or a random "
            "start phase per voice.",
            "96 kHz's extra bandwidth feeds the processing chain and its filters, not the ear, which "
            "stops near 20 kHz. Its job is headroom: distortion makes new highs, and the higher rate "
            "keeps them from folding back.",
            "Additive and subtractive synthesis are the same harmonics read two ways: one builds a "
            "waveform from them, one takes them away. Additive sets all harmonics at CPU cost; "
            "subtractive edits a band with a filter.",
            "Aliasing can be a timbre: a deliberately undersampled digital waveform grows inharmonic "
            "partials, much of the 1980s digital sound. The DX7's non-integer operator ratios went "
            "that way too.",
            "Oversampling is the synth's insurance: oscillators and distortion run at 2x or 4x and "
            "come back down at the output, pushing aliasing out of hearing. It costs CPU, and the "
            "decimation filter must be steep enough.",
            "44.1 kHz was not calculated but borrowed from video tape: PAL's 50 fields a second, 294 "
            "usable lines and 3 samples a line make exactly 44,100, and NTSC's 245 x 60 x 3 lands on the "
            "same number.",
            "FFT resolution is sample rate divided by block size, the reciprocal of the window: 1024 "
            "points at 48 kHz resolves 46.9 Hz, so bass notes blur, and a longer window separates "
            "them but smears them in time.",
            "A 256-sample buffer at 48 kHz is 5.3 ms of latency, and sound covers 34 cm in a millisecond, "
            "so buffer size is really a distance: on stage it decides whether you can play along with "
            "your own sound.",
            "The ear is most sensitive around 2 to 5 kHz and duller at both ends, so equal pressure "
            "is not equal loudness: the contours plot how much each band needs lifting, and at low "
            "volume the bass needs far more.",
            "A loud tone hides quieter components close to it in frequency, and the hiding weakens with "
            "distance; MP3 and AAC delete exactly those masked parts, which is how they reach a tenth of "
            "the size.",
            "Three dB scales measure different things: dBFS is headroom below full scale and 0 is the "
            "clip point, LUFS is perceived loudness and what streaming normalises to, dB SPL is air "
            "pressure. None converts into another.",
            "A sine peaks 3 dB above its RMS, a square level with it and a triangle 4.8 dB above, so "
            "equal RMS is not equal loudness, and two files at the same RMS can peak apart: a limiter "
            "watches peaks, the ear hears RMS.",
            "Two identical signals sum to +6 dB while two uncorrelated ones only +3 dB: identical "
            "voltages add, independent powers add as power; so two copies of a layer get louder and "
            "two different ones get thicker.",
            "A square at 50% duty has odd harmonics only; push the width off centre and even ones "
            "appear while the envelope widens, so sweeping PWM moves the harmonic structure, not the "
            "volume.",
            "Delay a signal a few milliseconds, mix it back, and peaks and notches appear every 1/delay "
            "in frequency - a comb; the shorter the delay the wider the teeth, and a short modulated "
            "delay is exactly what a flanger is.",
            "RT60 is the time a sound takes to fall 60 dB, the number behind the decay knob on every "
            "reverb: a cathedral runs past 8 seconds, a small room under 0.3, and 60 dB is one "
            "thousandth of the energy.",
            "A linear-phase filter delays every frequency equally and leaves phase intact, but its "
            "symmetric impulse pre-rings before the sound arrives; the harder the low cut the longer the "
            "ring.",
            "Linear interpolation is a low-pass in disguise, drooping as sinc squared, so a wavetable "
            "played through it sounds dull; sinc interpolation is the near-ideal rebuild but costs a row "
            "of coefficients per sample.",
            "Harmonic distortion adds energy at whole multiples of one input and needs a single tone, "
            "which reads as brighter; intermodulation adds sums and differences and needs two, which "
            "reads as mud.",
            "A symmetric soft clip such as tanh makes odd harmonics only, which reads square and hard; "
            "even ones need a curve that differs above and below, which is how tube flavour is added.",
            "Every periodic waveform is a stack of sines, one per harmonic at a multiple of the "
            "fundamental; the sine has no harmonics of its own, so timbre is that recipe of them, and "
            "filtering edits it.",
            "A square at 50% duty has odd harmonics only; push the width off centre and even ones appear "
            "while the whole envelope widens, so sweeping PWM moves the harmonic structure rather than "
            "the volume.",
            "Ring modulation multiplies two signals and keeps only sum and difference, both originals "
            "gone; an inharmonic ratio gives an inharmonic, bell-like metallic sound, which is why it "
            "cannot make a normal tone.",
            "Vibrato modulates frequency and grows sidebands spaced by the modulation rate either "
            "side of the note; tremolo only moves the level. Both languages swap the names, so the "
            "knob label is the only guide.",
            "A just fifth is 702 cents, the 3:2 ratio, and twelve-tone equal temperament spends 2 of them "
            "on every fifth so twelve of them close the octave exactly, the price of free modulation.",
            // -- inside a DAW: formats, latency, rendering ----------------------
            "Three formats exist because the host decides: VST3 is Steinberg's from 2008, AU arrived "
            "with OS X 10.2, AAX is Avid's 64-bit format from 2011. Logic will not load VST, Pro Tools "
            "will not load AU.",
            "Every plugin reports its own latency, and the host pads other tracks by the sum of a "
            "chain's delays - that is delay compensation. Pro Tools caps it at 16,383 samples, 341 ms "
            "at 48 kHz; TDM managed only 4,096.",
            "Before ASIO, Windows audio crossed the system mixer and cost hundreds of ms. Steinberg's "
            "ASIO, from 1997, let the host talk to the driver directly, down to a few ms. Core Audio "
            "never needed it.",
            "A 32-bit float has a 24-bit mantissa and an 8-bit exponent, so a mix bus keeps going "
            "past 0 dBFS and nothing clips mid-chain. It is not free: the converter returns to fixed "
            "point and cuts what is above full scale.",
            "44.1 and 48 kHz sit at 160:147, not a whole number, so converting means recomputing "
            "every sample through a polyphase filter. 44.1 to 88.2 just inserts zeros and filters. "
            "Mixing both rates adds a stage.",
            "LUFS averages loudness on a hearing-weighted curve; EBU R128 set broadcast to -23 LUFS "
            "in 2010. Spotify and YouTube normalize to -14, Apple Music to -16. A master at -9 just "
            "gets turned down.",
            "0 dBFS on a meter is not the waveform's peak: the curve between samples can go higher. "
            "That is true peak, estimated at 4x oversampling, and masters leave -1 dBTP as lossy "
            "codecs push peaks up.",
            "MIDI clock sends 24 pulses per quarter note, inherited from DIN sync: Roland ran 24, "
            "Korg 48, and 24 won. At 120 BPM a pulse lands every 20.8 ms, too coarse for groove, so "
            "hosts time in samples.",
            "Offline rendering ignores the real-time clock and runs far faster, so an album freezes "
            "in minutes. But it cannot wait: hardware inserts need the AD/DA trip, and plugins with "
            "randomness do not match.",
            "Older plugins receive parameter values per audio block - 256 samples is a 5.3 ms stair "
            "step you hear on a sweep. VST3 made it sample-accurate and ramped, so the same filter "
            "really is smoother.",
            "Quantize pulls notes onto a grid: a 1/16 note is a quarter of a beat. Triplets split a "
            "beat in three, at 66.7%. Swing pushes the second half later, usually 54% to 58%, and "
            "beyond that it reads as triplets.",
            "A host instantiates every plugin once at launch to learn its parameters, and one broken "
            "plugin can hang the whole scan - so modern hosts scan in a separate process. A missing "
            "plugin is usually a path problem.",
            "Pro Tools began as Sound Tools in January 1989: two tracks on a Mac, one Motorola 56001 "
            "doing EQ, fades and pitch-preserving stretch. The first Pro Tools, June 1991, reached "
            "four tracks for $6,000.",
            "Live 1.0 shipped on 30 October 2001 with one job: triggering audio loops. It had no MIDI "
            "- that came with Live 4 in 2004. Both views were there from version one; that skeleton "
            "has not changed.",
            "REAPER comes from Justin Frankel, author of Winamp and Gnutella; Cockos formed in 2004, "
            "first release December 2005. It offers 60 days of full features instead of a crippled "
            "demo, in a tiny installer.",
            "Ableton shipped Link with Live 9.6 in 2016: no MIDI clock, no master clock, no host. "
            "Devices on the network share one beat and phase, anyone can start or stop, and a tempo "
            "change reaches all of them.",
        };
    }

    /** Which line `pick` chose, so the card can number it: "03 / 16" makes a
        single fact read as one of a set rather than as a random sentence, and it
        gives a reader a way to say "number nine is wrong". */
    inline int pickIndex (const juce::StringArray& lines, juce::Random& rng)
    {
        return lines.isEmpty() ? -1 : rng.nextInt (lines.size());
    }

    /** The lines of the language's file, comments and blanks dropped; that
        language's built-in pool if the file is missing or has nothing left in
        it.

        Read every time rather than cached: the file is a few kilobytes, it is
        read once per editor construction at most, and "I edited it and nothing
        happened until I restarted the host" is the kind of surprise a cache
        buys.
    */
    inline juce::StringArray load (const juce::String& lang = "en")
    {
        const auto f = file (lang);
        if (! f.existsAsFile())
            return builtIn (lang);

        juce::StringArray out;
        for (const auto& raw : juce::StringArray::fromLines (f.loadFileAsString()))
        {
            const auto line = raw.trim();
            if (line.isEmpty() || line.startsWithChar ('#'))
                continue;
            out.add (line);
        }

        return out.isEmpty() ? builtIn (lang) : out;
    }

    /** The seed body: two comment lines and the whole pool, one fact per line. */
    inline juce::String seedText (const juce::String& lang)
    {
        juce::String text;
        if (lang == "zh")
            text << "# 一行一条冷知识。启动卡片从这里随机挑一条显示。\n"
                 << "# '#' 开头的是注释。不想要某条就删那一行；也可以自己加。\n"
                 << "\n";
        else
            text << "# One fact per line. The startup card shows one of these, picked at random.\n"
                 << "# '#' starts a comment. Delete a line you do not want; add your own.\n"
                 << "\n";

        for (const auto& line : builtIn (lang))
            text << line << "\n";

        return text;
    }

    /** True when the text carries the Latin-1 double-encoding the old
        String(const char*) trap produced. Measured on the real seeded file
        (2026-12-07): its header comment came through clean (the << path) but
        the pool body below is a wall of U+0080..U+00FF chars - 2600 of them
        in that file - and no user types hundreds of accented characters into
        a facts file. The threshold is a wall, not a whiff: an occasional é or
        ü in an edited line stays well under it.
    */
    inline bool looksDoubleEncoded (const juce::String& text)
    {
        int mojibake = 0;
        for (const auto c : text)
        {
            const auto v = (juce::uint32) c;
            if (v >= 0x80 && v < 0x100)
                ++mojibake;
        }
        return mojibake > 100;
    }

    /** Writes the starter files if there are none. Never overwrites: seeding
        both pools at once means the settings switch has a file to switch to on
        day one, whichever language a user starts in.

        One deliberate exception, measured on 2026-12-07: a zh seed written by
        the pre-fork-fix build carries the Latin-1 double-encoding of the old
        String(const char*) trap. That file is our defect, not user content -
        no user can have typed those U+0080..U+00FF chars - so it is re-seeded
        in place. Everything else keeps ADR-2's never-overwrite rule.

        A best-effort write, like everything else that touches the profile
        directory: a read-only profile is a real thing, and it costs nothing to
        carry on with the built-in pool.
    */
    inline void ensureFile()
    {
        for (const auto& lang : juce::StringArray { "en", "zh" })
        {
            const auto f = file (lang);
            if (f.existsAsFile())
            {
                if (lang == "zh")
                {
                    const auto existing = f.loadFileAsString();
                    if (! looksDoubleEncoded (existing))
                        continue;

                    f.getParentDirectory().createDirectory();
                    f.replaceWithText (seedText (lang));
                }
                continue;
            }

            f.getParentDirectory().createDirectory();
            f.replaceWithText (seedText (lang));
        }
    }


    /** One line from the list, chosen per call. */
    inline juce::String pick (const juce::StringArray& lines, juce::Random& rng)
    {
        const int i = pickIndex (lines, rng);
        return i < 0 ? juce::String() : lines[i];
    }
}
}
