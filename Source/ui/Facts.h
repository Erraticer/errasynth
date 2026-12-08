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
                utf8 ("在 ErraSynth 里，852 个控制项都能按名字从控制口调用，整套 patch 可以不碰界面搭出来。"),
                utf8 ("在 ErraSynth 里，Serum 1 和 Serum 2 的预设可以直接导入；两代容器都没加密，映射来自开源的 serum2vital。"),
                utf8 ("在 ErraSynth 里，波表存成 .errawt，一个逐帧的容器。浏览器也读 .vitaltable 和 .wav。"),
                utf8 ("在 ErraSynth 里，界面按 1060×701 逻辑像素排版，缩放五档（75% 到 200%），整幅一起缩放，控件不会错位。"),
                utf8 ("在 ErraSynth 里，两个滤波器没有串/并联开关。信号走法由调制矩阵决定，滤波器只负责声音本身。"),
                utf8 ("在 ErraSynth 里，底部键盘直接驱动引擎、不经过宿主，所以在没有键盘的宿主里也能弹。"),
                utf8 ("在 ErraSynth 里，吉祥物 Bobo 和 Pip 都是磁盘上的图片文件夹；加第三个角色只需加一个文件夹。"),
                utf8 ("在 ErraSynth 里，Glide 默认关闭（portamento time 为 -10）；force 关闭时，只在按住第一个键期间滑音。"),
                utf8 ("在 ErraSynth 里，AI 页要用键盘必须先获得许可，开关在 SETTINGS；关掉后它仍能读 patch，只是不发声。"),
                utf8 ("在 ErraSynth 里，目前只发布 Windows 版；macOS 能编译但不发布，Linux 未测试。"),
                utf8 ("在 ErraSynth 里，控制口对每个参数名接受三种拼写；拼错时返回 did you mean 提示，而不是空响应。"),
                utf8 ("在 ErraSynth 里，滚轮在连续参数上走 1%、在整数参数上走一格，所以 TRANSPOSE 能停在中间值。"),
                utf8 ("在 ErraSynth 里，Standalone 启动时不会自动打开 MIDI 输入，要到 SETTINGS 里选一个。"),
                utf8 ("在 ErraSynth 里，MPE 开启时弯音 ±48 半音、关闭时 ±2；开关在 SYSTEM 卡片，范围旋钮在 TUNING 卡片。"),
                utf8 ("在 ErraSynth 里，导入失败时撤销箭头旁会显示 FAILED 或 PARTIAL，点它能看缺哪个采样。"),
                utf8 ("在 ErraSynth 里，二进制里没有 Xfer 的代码：Serum 映射来自开源 serum2vital，引擎是 vital 的 GPLv3 fork。"),
                // -- 更大的音乐软件世界 ------------------------------------
                utf8 ("FL Studio 的厂商 2025 财年只靠 5 名全职员工做出 4671.6 万欧元收入、3044.1 万净利——终身免费更新是商业自杀的说法早就过时了。"),
                utf8 ("Cubase 15 内置的 Omnivocal 与 VX-beta 同出一门雅马哈歌声合成技术——后者是随 VOCALOID6 免费附赠的实时 VST3 插件。"),
                utf8 ("Live 里的字体叫 Ableton Sans，专有字体，Push 2 上首发、Live 10 起进软件。而 Ableton 官网几乎整站用的是 Futura PT。"),
                utf8 ("2021 年 Ableton 拒绝了 Diplo、Scooter Braun 和 Joshua Kushner 的投资，坚持自己持有自己。Diplo 的评语：非常无政府，非常朋克。"),
                utf8 ("Auto-Tune 源于午餐桌上的一句玩笑。发明人用地震信号处理找石油近 20 年；1997 年起，同一套数学开始找音准。"),
                utf8 ("FL Studio 2003 年前叫 FruityLoops，因为 Kellogg's 拿 Froot Loops 麦片挑战商标。改名反而带来了旧名字从没有过的正经名声。"),
                utf8 ("Bitwig 2009 年由四位前 Ableton 员工在柏林创立。Studio 1.0 等到 2014 年——2022 年还和 u-he 一起写了开源插件格式 CLAP。"),
                utf8 ("斯坦福最赚钱的专利出自音乐学院：FM 合成，70 年代独家授权给 Yamaha，版税超过 2000 万美元，养出了 DX7。"),
                utf8 ("MIDI 的第一次公开测试在 1983 年 1 月的 NAMM，一台 Prophet 600 连一台 Roland Jupiter-6。三十年后，两位发明人同获技术格莱美。"),
                utf8 ("VST 规范 1996 年随 Cubase 3.02 首发，当时只能做效果；到 1999 年 VST 2.0 才收 MIDI，乐器插件从此才有。"),
                utf8 ("Roland TR-808 于 1980 年上市、标价 1195 美元，只造了约 1.2 万台就在 1983 年停产——因为听着不像真鼓。二手价一度跌破 100 美元，后来成了嘻哈的底色。"),
                utf8 ("Xfer 的 Serum 于 2014 年发布；六年后 Vital 把完整合成引擎放进免费档位，Serum 2 的多引擎重做则等到 2025 年。"),
                // -- 音频与 DSP 常识 ---------------------------------------
                utf8 ("采样率必须高于信号最高频率的两倍，否则高频会折回低频，这叫混叠。振荡器先限带再取样，就是为这件事。"),
                utf8 ("分贝是对数刻度：+6 dB 约等于电压翻倍，+20 dB 是十倍；人耳觉得「响一倍」大约要 +10 dB。"),
                utf8 ("16 bit 音频有 65536 个电平，理论信噪比约 96 dB；24 bit 约 144 dB——每多 1 bit 大约多 6 dB。"),
                utf8 ("抖动（dither）是故意加一点噪声：让量化误差变成不相关的噪声，而不是跟信号纠缠的失真，低电平处最容易听出差别。"),
                utf8 ("滤波器斜率 12 dB/oct 是二阶、24 dB/oct 是四阶；斜率越陡相位旋转越多，砖墙响应还会在时域振铃。"),
                utf8 ("共振来自滤波器在截止频率附近抬高能量；反馈拉满时它会自激，滤波器本身变成一个正弦振荡器。"),
                utf8 ("DX7 上标着 FM 的其实是相位调制（PM）。相位调制不改变载波的平均频率，所以音高比真调频更稳。"),
                utf8 ("波表就是若干帧单周期波形加帧间插值；播放速率与音高解耦，所以同一套波形能在任意音高上演奏。"),
                utf8 ("锯齿波的谐波按 1/n 衰减，方波只有奇次谐波，三角波按 1/n² 且符号交替——音色差异就是谐波配比。"),
                utf8 ("单个振荡器的相位听不出来，但两个同频振荡器相位相反会互相抵消；很多「声音变薄」的问题就出在这里。"),
                utf8 ("96 kHz 多出来的带宽主要留给处理链和抗混叠滤波，人耳的听音上限仍然在 20 kHz 附近。"),
                utf8 ("相加合成与减法合成是同一套谐波的两个方向：一个从谐波搭出波形，一个从复杂波形里筛掉谐波。"),
                utf8 ("混叠也可以当音色用：故意欠采样的数字波形会产生非谐波分量，八十年代的「数码味」不少是这么来的。"),
                utf8 ("过采样是合成器内部的保险：振荡器和失真跑在 2x/4x 采样率上，出口再降回宿主采样率，把混叠推到听不见的位置。"),
            };

        return juce::StringArray {
            // -- this build (every line opens with "In ErraSynth") -------------
            "In ErraSynth, all 852 controls can be called by name over the control port "
            "- a whole patch can be built without touching the window.",
            "In ErraSynth, Serum 1 and Serum 2 presets import directly; neither container "
            "is encrypted and the mapping comes from the open-source serum2vital project.",
            "In ErraSynth, wavetables are stored as .errawt, a frame-by-frame container. "
            "The browser also reads .vitaltable and .wav.",
            "In ErraSynth, the window is laid out at 1060 x 701 logical pixels and scales in "
            "five steps from 75% to 200%, the whole picture at once, so nothing drifts.",
            "In ErraSynth, the two filters have no series/parallel switch. Routing belongs to "
            "the modulation matrix; the filter only makes the sound.",
            "In ErraSynth, the keyboard at the bottom drives the engine directly rather than "
            "the host, which is why it works in a host with no keyboard of its own.",
            "In ErraSynth, Bobo and Pip are both folders of pictures on disk, so a third "
            "character is a new folder and not a new release.",
            "In ErraSynth, Glide is off by default (portamento time -10); with force off it "
            "slides only while the first key is held.",
            "In ErraSynth, the AI page needs permission before it can press keys; the switch "
            "is in SETTINGS, and off it can still read the patch, it just plays nothing.",
            "In ErraSynth, this build ships for Windows only; macOS compiles but is not "
            "published, and Linux is untested.",
            "In ErraSynth, the control port accepts three spellings of every parameter name "
            "and answers a wrong one with a did-you-mean hint instead of nothing.",
            "In ErraSynth, the wheel steps 1% on a continuous knob and one detent on an "
            "integer one, so TRANSPOSE can stop between whole semitones.",
            "In ErraSynth, Standalone does not open a MIDI input on its own; pick one in "
            "SETTINGS.",
            "In ErraSynth, MPE bends +/-48 semitones when on and +/-2 when off; the switch is "
            "on the SYSTEM card and the range knob on TUNING.",
            "In ErraSynth, a failed import lights FAILED or PARTIAL beside the undo arrows; "
            "click it to see which sample was missing.",
            "In ErraSynth, no Xfer code is in the binary: the Serum mapping is the open-source "
            "serum2vital project and the engine is a GPLv3 fork of vital.",
            // -- the wider music-software world ---------------------------------
            "FL Studio's maker closed FY2025 with 5 full-time employees, EUR 46.7m of "
            "revenue and EUR 30.4m after tax - the 'lifetime free updates are suicide' "
            "era is long over.",
            "Omnivocal, shipped inside Cubase 15, runs on the same Yamaha singing-synthesis "
            "lineage as VX-beta - the real-time VST3 vocal plugin Yamaha bundles free "
            "with VOCALOID6.",
            "The font inside Live is Ableton Sans, a proprietary face that debuted on Push 2 "
            "and reached the software with Live 10. Ableton's website is set almost "
            "entirely in Futura PT.",
            "In 2021 Ableton turned down investment from Diplo, Scooter Braun and Joshua "
            "Kushner to keep owning itself. Diplo's verdict: 'very anarchic and punk'.",
            "Auto-Tune started as a lunch-table joke. Its inventor had spent nearly 20 years "
            "using seismic signal processing to find oil; in 1997 the same math started "
            "finding pitch.",
            "FL Studio was FruityLoops until 2003, when Kellogg's challenged the name over "
            "its Froot Loops cereal. The rename is credited with credibility the fruity "
            "one never had.",
            "Bitwig was founded in Berlin in 2009 by four ex-Ableton people. Studio 1.0 took "
            "until 2014 - and in 2022 the same shop co-authored the open-source CLAP "
            "plugin format with u-he.",
            "Stanford's most lucrative patent came out of the music department: FM synthesis, "
            "licensed to Yamaha in the 70s, earning the university over $20m and powering "
            "the DX7.",
            "MIDI's first public test ran between a Prophet 600 and a Roland Jupiter-6 at "
            "NAMM, January 1983. Thirty years later, both inventors shared a Technical "
            "Grammy for it.",
            "The VST spec shipped with Cubase 3.02 in 1996 and could only process audio; "
            "MIDI arrived with VST 2.0 in 1999, which is when instrument plugins became "
            "possible.",
            "The Roland TR-808 listed at $1,195 in 1980, sold about 12,000 units and was "
            "dropped in 1983 for sounding unlike a drum kit - secondhand they fell below "
            "$100, and then hip-hop made them the sound of everything.",
            "Xfer's Serum shipped in 2014; six years later Vital put a full synthesis engine "
            "on a free tier, and Serum 2's multi-engine rebuild only answered in 2025.",
            // -- audio and DSP general knowledge ---------------------------------
            "A sample rate must be more than twice the highest frequency present, or the top "
            "of the band folds back as aliasing. Band-limiting an oscillator before sampling "
            "is exactly this.",
            "Decibels are a log scale: +6 dB is about double the voltage, +20 dB ten times, "
            "and the ear needs roughly +10 dB to hear something as twice as loud.",
            "16-bit audio has 65,536 levels and about 96 dB of theoretical signal-to-noise; "
            "24-bit is about 144 dB - roughly 6 dB for every extra bit.",
            "Dither adds a little noise on purpose so quantization error becomes unrelated "
            "noise instead of distortion tied to the signal; low levels show it first.",
            "Filter slope: 12 dB/oct is second order, 24 dB/oct fourth. The steeper the "
            "slope the more phase rotation, and a brick wall rings in the time domain.",
            "Resonance is the filter lifting energy around its cutoff; wound all the way up "
            "the feedback self-oscillates and the filter becomes a sine oscillator.",
            "What the DX7 calls FM is really phase modulation. PM leaves the carrier's average "
            "frequency alone, so the pitch holds steadier than true frequency modulation.",
            "A wavetable is a set of single-cycle frames plus interpolation between them. "
            "Playback rate is decoupled from pitch, so one table plays at any note.",
            "A sawtooth's harmonics fall off as 1/n, a square has only odd ones, a triangle "
            "as 1/n squared with alternating sign; timbre is which harmonics, at what level.",
            "Phase is inaudible on a single oscillator, but two at the same frequency in "
            "opposite phase cancel - a lot of thin-sounding patches start here.",
            "The extra bandwidth of 96 kHz goes to the processing chain and the anti-alias "
            "filters, not to the ear, which still stops near 20 kHz.",
            "Additive and subtractive synthesis are the same harmonics in two directions: one "
            "builds a waveform out of them, the other takes them away.",
            "Aliasing can be a timbre: a deliberately undersampled digital waveform grows "
            "inharmonic partials, which is much of the 1980s digital sound.",
            "Oversampling is the synth's own insurance: oscillators and distortion run at 2x "
            "or 4x and come back down at the output, pushing aliasing out of hearing.",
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
