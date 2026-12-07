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

    /** What a machine with no facts file shows. Two pools: product facts are
        true of this build as it ships - no roadmap, no maybe - because a card
        that says something untrue is worse than no card at all. Industry facts
        are history of the wider music-software world; each was checked against
        a public source when it was written, and dated ones (a fiscal year, a
        release year) stay true as history even when newer numbers exist. The
        Chinese pool is a faithful retelling of the English one, written for the
        card's width rather than translated word for word. Keep a line to about
        two lines' worth of glyphs; a longer one is clipped rather than shrunk
        (see StartupCard::paint).
    */
    inline juce::StringArray builtIn (const juce::String& lang = "en")
    {
        if (lang == "zh")
            return juce::StringArray {
                // -- 本构建 ------------------------------------------------
                utf8 ("852 个控制项，每一个都能在控制口按名字调用——整个 patch 可以完全不碰窗口就搭出来。"),
                utf8 ("Serum 1 和 Serum 2 预设能直接导入，因为两代容器都没加密。参数映射来自开源的 serum2vital 项目。"),
                utf8 ("波表格式是 .errawt：一帧一帧的容器。浏览器照旧读取它一直支持的 .vitaltable 和 .wav。"),
                utf8 ("窗口是 1060 x 701 逻辑像素，从 75% 到 200% 分五档缩放。整个界面作为一幅画缩放，什么都不会跑位。"),
                utf8 ("滤波器上没有串/并联开关。走线是调制矩阵的事，再给滤波器一个位置的说法就等于有两个答案。"),
                utf8 ("底部的键盘走引擎，不走宿主——这就是为什么它在没有键盘的宿主里也能弹。"),
                utf8 ("桌面吉祥物是 Bobo 或 Pip。它们都是磁盘上的图片文件夹，所以第三个角色是一个文件夹，不是一个新版本。"),
                utf8 ("Glide 默认关（portamento time -10）。force 关着时，只在按住第一个键的期间滑音。"),
                utf8 ("AI 页要按键必须经你允许。开关在 SETTINGS；关掉后它仍能分析 patch——只是不出声。"),
                utf8 ("本构建只发 Windows。macOS 能编译但没发布，Linux 没测过——所以只说自己测过的那句话。"),
                utf8 ("控制口接受每个参数名的三种拼写，遇到不认识的会回你一句 did you mean，而不是沉默。"),
                utf8 ("滚轮在连续旋钮上走 1%，在整数旋钮上走一格——所以 TRANSPOSE 是在动，而不是被四舍五入回原地。"),
                utf8 ("Standalone 不会自己打开 MIDI 输入。去 SETTINGS 里挑一个；扫描插件的宿主也不会替你开设备。"),
                utf8 ("MPE 弯音 +/-48 半音；不开 MPE 是 +/-2。开关在 SYSTEM 卡片，范围旋钮在 TUNING——分成两张卡片是故意的。"),
                utf8 ("导入失败时，撤销箭头旁会短暂亮起 FAILED 或 PARTIAL。点它能看到预设要的是哪一个采样。"),
                utf8 ("二进制里没有 Xfer 的代码：Serum 映射来自开源的 serum2vital 项目，引擎是 vital 的 GPLv3 fork。"),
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
            };

        return juce::StringArray {
            // -- this build --------------------------------------------------
            "852 controls, every one addressable by name over the control port "
            "- a whole patch can be built without ever touching the window.",
            "Serum 1 and Serum 2 presets import because both containers are unencrypted. "
            "The parameter mapping comes from the open-source serum2vital project.",
            "The wavetable format is .errawt: a container of frames. The browser still "
            "reads the .vitaltable and .wav tables it always has.",
            "The window is 1060 x 701 logical pixels, drawn in five steps from 75% to 200%. "
            "The whole layout scales as one picture, so nothing drifts.",
            "There is no series/parallel switch on the filters. Routing is the matrix's "
            "job, and a second way to say where a filter sits would be a second answer.",
            "The keyboard at the bottom plays through the engine, not through the host - "
            "which is why it works in a host with no keyboard of its own.",
            "The desktop mascot can be Bobo or Pip. Both are folders of pictures on disk, "
            "so a third character is a folder, not a release.",
            "Glide is off by default (portamento time -10). With force off it slides only "
            "while the first key is held down.",
            "The AI page may press the keyboard only if you allow it. The switch is in "
            "SETTINGS; off, it can still analyze the patch - it just plays nothing.",
            "This build ships for Windows. macOS is built but not published, and Linux is "
            "untested - so the only claim being made is the one that was measured.",
            "The control port accepts three spellings of every parameter name, and refuses "
            "an unknown one with a 'did you mean' rather than silence.",
            "The wheel steps 1% on a continuous knob and one detent on an integer one - "
            "which is why TRANSPOSE moves instead of being rounded back where it started.",
            "Standalone does not open a MIDI input on its own. Pick one in SETTINGS; a host "
            "that scans the plugin never opens a device either.",
            "MPE bends +/-48 semitones; without it the range is +/-2. The switch is on the "
            "SYSTEM card and the range knob is on TUNING - two cards on purpose.",
            "A failed import briefly lights FAILED or PARTIAL beside the undo arrows. Click "
            "it to see exactly which sample the preset asked for.",
            "No Xfer code is in the binary: the Serum mapping is the open-source serum2vital "
            "project, and the engine is a GPLv3 fork of vital.",
            // -- the wider music-software world -------------------------------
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
            "Grammy for it."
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
