#pragma once

#include <algorithm>
#include <iterator>

#include <juce_core/juce_core.h>

#include "UiSettings.h"

namespace osui::facts
{
    inline juce::String fileNameFor (const juce::String& lang)
    {
        return lang == "zh" ? "facts.zh.txt" : "facts.txt";
    }

    inline juce::File file (const juce::String& lang)
    {
        return UiSettings::folder().getChildFile (fileNameFor (lang));
    }

    inline juce::String utf8 (const char* text) { return juce::String::fromUTF8 (text); }

    // Keep each pair together and short enough to read on the fixed startup card.
    inline juce::StringArray builtIn (const juce::String& lang)
    {
        struct Fact { const char* en; const char* zh; };
        static constexpr Fact entries[] {
            { "On OSC, double-click an oscillator's waveform to open its wavetable editor.",
              "在 OSC 页双击振荡器波形，即可打开它的波表编辑器。" },
            { "Try FRAME BLEND on a slow wavetable sweep. It blends adjacent frames when spectral morph is off.",
              "慢扫波表时试试 FRAME BLEND。关闭频谱变形后，它会混合相邻帧。" },
            { "In the wavetable editor, PLAY POS follows the modulated playback position. FRAME selects the frame you edit.",
              "波表编辑器里，PLAY POS 跟随调制后的播放位置，FRAME 选择要编辑的帧。" },
            { "Drag an LFO source onto a knob to connect it. Hold a note and listen as the LFO moves the setting.",
              "把 LFO 调制源拖到旋钮上建立连接。按住一个音，听 LFO 带来的变化。" },
            { "In the modulation matrix, drag an amount bar left or right to set the depth. Double-click it to reset.",
              "在调制矩阵中左右拖动深度条即可调整调制量，双击可重置。" },
            { "On FX, drag a pedal to change the order. Try distortion both before and after delay.",
              "在 FX 页拖动踏板可以换顺序。试试把失真分别放在延迟的前面和后面。" },
            { "Click the keyboard along the bottom to audition a patch with your mouse.",
              "用鼠标点击底部键盘，就能即刻试听当前音色。" },
            { "Right-click the mascot and open Character. Try Bobo or Pip if they came with your build.",
              "右键点击吉祥物，打开 Character。如果安装包带了 Bobo 或 Pip，可以在这里切换。" },
            { "Choose Character > Open Mascots Folder. Drop in a pack with its mascot.json, then reopen the menu to find it.",
              "选择 Character > Open Mascots Folder，放入含 mascot.json 的角色文件夹，再次打开菜单即可找到。" },
            { "In the mascot menu, turn on Tempo readout and hover over the character to see the BPM.",
              "在吉祥物菜单打开 Tempo readout，再把鼠标悬停在角色上，即可查看 BPM。" },
#if JUCE_MAC
            { "On macOS, choose a content folder in Settings. Save presets outside the app and plug-in bundles.",
              "在 macOS 设置里选择内容文件夹。预设请保存在应用和插件包之外。" },
#else
            { "With the Bridge installed on Windows, choose EXTERNAL AGENT and COPY MCP CONFIG to connect a compatible client.",
              "在 Windows 安装 Bridge 后，可通过 EXTERNAL AGENT 的 COPY MCP CONFIG 连接兼容客户端。" },
#endif
            { "A wavetable holds single-cycle shapes. Scanning through them changes the waveform while the note sustains.",
              "波表储存一组单周期波形。按住一个音扫过各帧，变化的是波形。" },
            { "Try a saw and a square wave at the same pitch. The ideal square wave has only odd harmonics.",
              "试着弹同一个音高的锯齿波和方波。理想方波只含奇次谐波。" },
            { "In an ideal triangle wave, harmonics fall off faster than in a square wave. Listen for the softer top end.",
              "理想三角波的谐波比方波衰减更快。对比试听，留意三角波更柔和的高频。" },
            { "Two identical waves at opposite polarity cancel when mixed at the same level.",
              "两个完全相同的波形，如果极性相反、音量相同，混合时会相互抵消。" },
            { "Aliasing folds frequencies above half the sample rate back into the sampled band.",
              "混叠会把超过采样率一半的频率折回到采样频带里。" },
            { "A gain of about +6 dB doubles signal amplitude. Perceived loudness also depends on the sound and the listener.",
              "增益约 +6 dB 会让信号振幅翻倍。听起来有多响还取决于声音本身和听者。" },
            { "Dither adds a little noise before reducing bit depth. It trades correlated quantization distortion for noise.",
              "降低位深前加入少量抖动噪声，可以把与信号相关的量化失真转化为噪声。" },
            { "Resonance emphasizes frequencies near a filter's cutoff. Sweep cutoff while holding a note to hear the peak move.",
              "共振会突出滤波器截止频率附近的声音。按住一个音扫动截止频率，听听这个峰怎样移动。" },
            { "A high-pass filter attenuates lows. A low-pass attenuates highs. Try both on the same bright sound.",
              "高通滤波器衰减低频，低通衰减高频。可以用同一个明亮音色对比试听。" },
            { "Mixing a sound with a very short delayed copy creates a comb filter, with regularly spaced peaks and dips.",
              "把声音与极短的延迟副本混合，会形成梳状滤波，频谱上出现等间距的峰谷。" },
            { "Vibrato varies pitch. Tremolo varies level. Try a slow LFO on each to hear the difference.",
              "颤音（vibrato）改变音高，震音（tremolo）改变音量。分别接上慢速 LFO，听听区别。" },
            { "Ring modulation of two sine waves creates tones at their sum and difference frequencies.",
              "用两个正弦波做环形调制，会产生频率等于两者之和与之差的分量。" },
            { "For a pulse wave, changing the width changes the balance of harmonics even if the pitch stays fixed.",
              "脉冲波的脉宽会改变谐波比例，即使音高保持不变。" },
            { "At 48 kHz, a 1,024-point FFT puts bins about 47 Hz apart. A longer analysis window can separate closer tones.",
              "在 48 kHz 下，1,024 点 FFT 的频点间隔约为 47 Hz。更长的分析窗有助于分辨更接近的音。" },
            { "White noise has equal power per hertz. Pink noise has equal power per octave.",
              "白噪声在每赫兹上的功率相等，粉红噪声在每个八度里的功率相等。" },
            { "An octave doubles frequency. In twelve-tone equal temperament, each semitone multiplies it by the same ratio.",
              "升高一个八度，频率翻倍。十二平均律里，每升高一个半音，频率都乘以同一个比例。" },
            { "Three eighth-note triplets fit in the time of two straight eighth notes.",
              "三个八分音符三连音，占用两个普通八分音符的时长。" },
            { "Saturation can add harmonics to a sine wave. Compare at similar loudness so level does not mask the change.",
              "饱和可以为正弦波增加谐波。尽量在相近响度下对比，以免音量掩盖音色差异。" },
            { "At 48 kHz, a 256-sample buffer spans about 5.3 ms. The full input-to-output latency can be higher.",
              "在 48 kHz 下，256 采样的缓冲区约为 5.3 毫秒。实际输入到输出的延迟可能更长。" },
        };

        juce::StringArray lines;
        for (const auto& entry : entries)
            lines.add (utf8 (lang == "zh" ? entry.zh : entry.en));
        return lines;
    }

    // Fingerprints of complete, unedited factory seeds from 9dc4103 and the
    // preceding content revisions. Compare the entire text (including comments
    // and order) after normalising line endings. Never rewrite an existing file.
    inline bool isLegacySeed (const juce::String& text, const juce::String& lang)
    {
        static constexpr juce::uint64 en[] { 0x3ac78d716e97b6bbULL, 0xcc18c545ef898292ULL, 0x1ff78d49a37116c7ULL, 0xf42f8c81552dce07ULL };
        static constexpr juce::uint64 zh[] { 0x95bf3f0c9682348bULL, 0x4783e20800ead648ULL, 0x4498f5c04aa7ba49ULL, 0x5df3356cf11446eeULL };
        const auto digest = static_cast<juce::uint64> (text.replace ("\r\n", "\n").hashCode64());
        const auto& seeds = lang == "zh" ? zh : en;
        return std::find (std::begin (seeds), std::end (seeds), digest) != std::end (seeds);
    }

    inline juce::StringArray load (const juce::String& lang)
    {
        const auto f = file (lang);
        if (! f.existsAsFile())
            return builtIn (lang);

        const auto text = f.loadFileAsString();
        if (isLegacySeed (text, lang))
            return builtIn (lang);

        juce::StringArray lines;
        for (const auto& raw : juce::StringArray::fromLines (text))
        {
            const auto line = raw.trim();
            if (line.isNotEmpty() && ! line.startsWithChar ('#'))
                lines.addIfNotAlreadyThere (line);
        }
        return lines;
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

    inline void ensureFile()
    {
        for (const auto& lang : juce::StringArray { "en", "zh" })
        {
            const auto f = file (lang);
            if (f.exists())
                continue;

            // Two hosts can start against the same fresh profile.
            juce::InterProcessLock lock ("ErraSynth facts " + juce::String (f.getFullPathName().hashCode64()));
            if (lock.enter (0))
            {
                if (! f.exists() && f.getParentDirectory().createDirectory().wasOk())
                    f.appendText (seedText (lang));
                lock.exit();
            }
        }
    }
}
