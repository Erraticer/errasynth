#pragma once
#include "ProjectDemoSave.h"
#include "UiSettings.h"

namespace osui
{
    // Keep DEMO immutable. Only the explicit, still-current confirmation
    // can transfer its editable projection to the existing ROLL history.
    class DemoProjectCopy final : public juce::Component
    {
        using Processor = ErraSynthAudioProcessor;
        using Snapshot = std::shared_ptr<const Processor::PresetDemo>;

    public:
        explicit DemoProjectCopy (Processor& p) : proc_ (p)
        {
            setComponentID ("rollDemoCopyPrompt");
            setWantsKeyboardFocus (true);
            cancel_.setComponentID ("rollDemoCopyCancel");
            cancel_.onClick = [this] { dismiss(); };
            addAndMakeVisible (cancel_);
            resetAccept();
            refreshColours();
        }

        std::function<void (Snapshot)> onConfirmed, onExport, onWheel;

        void open (Snapshot demo)
        {
            if (isVisible()) return;
            extraLines_ = 0;
            zh_ = UiSettings::get().factLanguage() == "zh";
            if (! demo || demo->pattern.count <= 0)
                return error (tr ("There are no DEMO notes to copy.", "DEMO 中没有可复制的音符。"));
            if (demo != proc_.presetDemo())
                return changed();
            const auto& p = demo->pattern;
            if (p.count > p.kMaxNotes || p.length != p.clampedLength())
                return error (tr ("This DEMO is too large for PROJECT.", "DEMO 超出了 PROJECT 容量。"));
            // A short overlap in the source can disappear at 96 PPQ. Pair
            // by channel and examine completed intervals in end-time order.
            // An on before another track's off at the same tick is valid.
            int held[16 * 128] {}, finished[128] {}, pairs = 0;
            int firstChannel = -1;
            bool multipleChannels = false, tempoChanges = false;
            // Only intervals of positive duration count. Repeated tempo
            // events or same-tick overrides need not change the performance.
            int micros = 500000, firstTempo = 0;
            bool tempoAtStart = false;
            double since = 0;
            auto observeTempo = [&] (double time)
            {
                if (time <= since) return;
                if (firstTempo == 0) firstTempo = micros;
                else if (firstTempo != micros) tempoChanges = true;
            };
            for (const auto& event : demo->events)
            {
                const int kind = event.status >> 4;
                if (event.status == 255)
                {
                    if (event.tick == 0) tempoAtStart = true;
                    observeTempo (event.time);
                    since = event.time;
                    micros = event.value;
                    continue;
                }
                if (kind != 8 && kind != 9) continue;
                if (event.key < 0 || event.key > 127)
                    return error (tr ("A MIDI key is outside the PROJECT range.", "MIDI 音高超出了 PROJECT 范围。"));
                auto& start = held[(event.status & 15) * 128 + event.key];
                if (kind == 9 && event.value)
                {
                    const int channel = event.status & 15;
                    if (firstChannel < 0) firstChannel = channel;
                    else if (firstChannel != channel) multipleChannels = true;
                    start = event.tick + 1; // zero means no active note
                }
                else if (start)
                {
                    if (event.tick < start)
                        return error (tr ("A DEMO note has no duration. PROJECT was left unchanged.", "DEMO 含无时长的音符，PROJECT 未更改。"));
                    if (start - 1 < finished[event.key])
                        return error (tr ("Notes of the same pitch overlap in the original MIDI.\n"
                                          "Use MIDI to export the original performance instead.",
                                          "原始 MIDI 中有相同音高的音符重叠。\n请使用 MIDI 按钮导出原始演奏。"));
                    finished[event.key] = event.tick;
                    start = 0;
                    ++pairs;
                }
            }
            observeTempo (demo->seconds);
            if (pairs != p.count) return error (tr ("The DEMO notes could not be matched safely.", "无法准确配对 DEMO 音符。"));
            int end[128] {};
            for (int i = 0; i < p.count; ++i)
            {
                const auto& n = p.notes[i];
                if (n.pitch < 0 || n.pitch > 127 || n.start < 0 || n.length < 1
                    || n.start > p.length - n.length)
                    return error (tr ("These notes do not fit in the PROJECT loop.", "这些音符超出了 PROJECT 循环。"));
                // The SMF reader supplies notes in time order. A channel
                // merge or rounding to 96 PPQ can collide at the same key.
                if (n.start < end[n.pitch])
                    return error (tr ("Notes of the same pitch overlap on the PROJECT grid.\n"
                                      "Use MIDI to export the original performance instead.",
                                      "量化到 PROJECT 网格后，相同音高的音符出现重叠。\n请使用 MIDI 按钮导出原始演奏。"));
                end[n.pitch] = n.start + n.length;
            }
            const auto revision = proc_.notePatternRevision();
            const auto owner = proc_.patternHistoryRevision();
            const auto sound = proc_.previewEditEpoch();
            const auto ticket = ++ticket_;
            const auto count = proc_.notePattern().count;
            const bool wheels = demo->modWheelCount || demo->pitchBendCount;
            title_ = count ? tr ("Replace the PROJECT phrase?", "替换 PROJECT 乐句？")
                           : tr ("Copy to PROJECT?", "复制到 PROJECT？");
            if (zh_)
            {
                message_ = juce::String::fromUTF8 ("复制 ") + juce::String (p.count) + juce::String::fromUTF8 (" 个音符");
                if (count) message_ << juce::String::fromUTF8 ("，替换 PROJECT 中的 ") << count << juce::String::fromUTF8 (" 个音符");
                message_ << juce::String::fromUTF8 ("。");
            }
            else
            {
                const auto notes = juce::String (p.count) + (p.count == 1 ? " DEMO note" : " DEMO notes");
                message_ = count ? juce::String ("Replace ") + juce::String (count)
                                    + (count == 1 ? " PROJECT note with " : " PROJECT notes with ") + notes + "."
                                 : "Copy " + notes + " to the editable piano roll.";
            }
            message_ << tr ("\nThe DEMO loop replaces the current loop and swing.", "\nDEMO 循环将替换当前循环和摇摆设置。")
                     << tr ("\nVelocities stay. Timing rounds to 1/96 of a beat.", "\n保留力度，时值按 1/96 拍取整。");

            // Same clock choice as Save preset + MIDI, sampled only when opening.
            // uiBpm retains the last host report even if the host stops sending it.
            const double host = proc_.uiBpm();
            const double project = host > 0.0 ? host : proc_.internalBpm();
            const auto bpm = [] (double value)
            {
                return juce::String (value, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " BPM";
            };
            if (tempoChanges)
                message_ << tr ("\nTempo changes skipped.", "\n不复制变速。");
            else if (tempoAtStart && firstTempo > 0)
                message_ << "\nDEMO " << bpm (60000000.0 / firstTempo) << tr (".", "。");
            else
                message_ << tr ("\nDEMO 120 BPM (default).", "\nDEMO 120 BPM（默认）。");

            if (std::isfinite (project) && project >= 20.0 && project <= 300.0)
                message_ << tr (" PROJECT uses ", "PROJECT 采用 ") << bpm (project)
                         << (host > 0.0 ? tr (" (last host report).", "（宿主上次上报）。")
                                        : tr (" (internal).", "（内部）。"));
            else
                message_ << tr (" PROJECT tempo unavailable.", "PROJECT 速度不可用。");
            if (multipleChannels) message_ << tr ("\nNote channels merge into channel 1.", "\n多个音符通道合并到通道 1。");
            else if (firstChannel > 0) message_ << tr ("\nNotes export on channel 1.", "\n音符将从通道 1 导出。");
            message_ << tr ("\nThe original DEMO stays intact. You can undo the copy.", "\n原始 DEMO 保持不变。复制后可撤销。");

            using Result = Processor::PresetDemo::WheelCopy;
            errasynth::PatternWheel lane;
            const auto result = demo->projectWheel (lane);
            const bool keep = result == Result::available;
            if (proc_.notePattern().wheel.count)
            {
                message_ << tr ("\nCopying replaces the current PROJECT wheel data.", "\n复制将替换 PROJECT 现有的调制轮数据。");
                ++extraLines_;
            }
            if (result != Result::absent)
            {
                ++extraLines_;
                if (keep)
                    message_ << tr ("\nCopy with CC1 keeps ", "\n带 CC1 复制可保留 ") << lane.count
                             << tr (lane.count == 1 ? " wheel point at its beat position." : " wheel points at their beat positions.",
                                    " 个调制轮控制点，按原拍位播放。");
                else if (result == Result::channels)
                    message_ << tr ("\nCC1 requires all notes and CC1 on the same MIDI channel.", "\n音符与 CC1 分属不同通道，无法保留调制轮。");
                else if (result == Result::boundary)
                    message_ << tr ("\nThe final CC1 point needs a matching point at the loop start.", "\n循环终点的 CC1 缺少相同数值的起点，无法保留。");
                else if (result == Result::grid)
                    message_ << tr ("\nCC1 falls outside the loop or off the 960 PPQ grid.", "\nCC1 超出循环或无法精确对齐 960 PPQ 网格。");
                else
                    message_ << tr ("\nToo many CC1 points or too close together. Save the original MIDI.", "\nCC1 控制点过多或过密，请保存原始 MIDI。");
            }
            juce::StringArray omitted;
            auto add = [&] (int n, const char* en, const char* zh)
            {
                if (n) omitted.add (juce::String (n) + " " + tr (en, zh));
            };
            if (! keep) add (demo->modWheelCount, "CC1", "个调制轮控制点 (CC1)");
            add (demo->pitchBendCount, demo->pitchBendCount == 1 ? "pitch bend" : "pitch bends", "个弯音点");
            add (demo->otherControlCount, "other CC", "条其他 CC");
            add (demo->otherChannelCount, "other MIDI", "条其他 MIDI 消息");
            loss_.clear();
            if (keep && omitted.isEmpty())
                loss_ = tr ("CC1 stays on the timeline. Choose notes only to omit CC1.", "仅复制音符会略过 CC1。移动音符不会移动调制轮控制点。");
            else if (keep)
                loss_ = tr ("Both options omit   ", "两种复制都略过 ") + omitted.joinIntoString ("   /   ");
            else if (! omitted.isEmpty())
            {
                if (zh_) loss_ = juce::String::fromUTF8 ("仅复制音符将略过 ") + omitted.joinIntoString (juce::String::fromUTF8 ("、"));
                else if (omitted.size() == 1 && demo->modWheelCount)
                    loss_ = "The copy skips " + juce::String (demo->modWheelCount)
                          + (demo->modWheelCount == 1 ? " mod wheel point (CC1)" : " mod wheel points (CC1)");
                else loss_ = "Not copied   " + omitted.joinIntoString ("   /   ");
            }

            // A queued Button::triggerClick targets the component, not the
            // onClick captured at key-down. Never reuse a cancelled target.
            resetAccept (keep);
            if (keep)
            {
                accept_->setColour (juce::TextButton::buttonColourId, kWidgetBg);
                accept_->setColour (juce::TextButton::textColourOffId, kHeadingText);
            }
            accept_->setButtonText (wheels ? tr ("Copy notes only", "仅复制音符")
                : count ? tr ("Replace PROJECT", "替换 PROJECT") : tr ("Copy to PROJECT", "复制到 PROJECT"));
            auto act = [safe = juce::Component::SafePointer<DemoProjectCopy> (this),
                        ticket, revision, owner, sound, demo] (bool save, bool includeWheel = false)
            {
                if (! safe || ticket != safe->ticket_ || ! safe->isVisible()
                    || ! safe->getParentComponent() || ! safe->getParentComponent()->isVisible()) return;
                auto& proc = safe->proc_;
                if (revision != proc.notePatternRevision() || owner != proc.patternHistoryRevision()
                    || sound != proc.previewEditEpoch() || demo != proc.presetDemo())
                    return safe->changed();
                safe->dismiss();
                if (! safe || safe->ticket_ != ticket + 1) return;
                auto callback = save ? safe->onExport : includeWheel ? safe->onWheel : safe->onConfirmed;
                if (callback) callback (demo);
            };
            accept_->onClick = [act] { act (false); };
            wheel_.reset();
            if (keep)
            {
                wheel_ = std::make_unique<juce::TextButton> (tr ("Copy with CC1", "带 CC1 复制"));
                wheel_->setComponentID ("rollDemoCopyWheel");
                wheel_->setColour (juce::TextButton::buttonColourId, kAccentOsc.base);
                wheel_->setColour (juce::TextButton::textColourOffId, ostheme::inkOn (kAccentOsc.base, juce::Colours::black));
                wheel_->onClick = [act] { act (false, true); };
                addAndMakeVisible (*wheel_);
            }
            export_.reset();
            if (wheels)
            {
                export_ = std::make_unique<juce::TextButton> (tr ("Save original MIDI…", "保存原始 MIDI…"));
                export_->setComponentID ("rollDemoCopyExport");
                export_->onClick = [act] { act (true); };
                addAndMakeVisible (*export_);
            }
            show (true);
        }

        void refreshColours()
        {
            ostheme::skinColour (cancel_, juce::TextButton::buttonColourId, kWidgetBg);
            ostheme::skinColour (cancel_, juce::TextButton::textColourOffId, kHeadingText);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope scope (*this);
            g.fillAll (juce::Colours::black.withAlpha (.38f));
            auto r = card();
            neu::raised (g, r.toFloat(), 7.f, kWidgetBg, .85f);
            g.setColour (kHeadingText.withAlpha (.22f));
            g.drawRoundedRectangle (r.toFloat().reduced (.5f), 7.f, 1.f);
            r.reduce (20, 16);
            g.setColour (kHeadingText);
            g.setFont (zh_ ? chineseFont (16.f) : valueFont (16.f));
            g.drawText (title_, r.removeFromTop (24), juce::Justification::centredLeft);
            r.removeFromTop (7);
            r.removeFromBottom (38);
            if (! loss_.isEmpty())
            {
                const auto strip = r.removeFromBottom (30);
                g.setColour (kAccentOsc.base.withAlpha (.14f));
                g.fillRoundedRectangle (strip.toFloat(), 4.f);
                g.setColour (kAccentOsc.base);
                g.fillRect (strip.withWidth (3));
                g.setColour (kHeadingText);
                g.setFont (zh_ ? chineseFont (15.f).boldened() : valueFont (15.f));
                g.drawFittedText (loss_, strip.reduced (10, 0), juce::Justification::centredLeft, 1, .76f);
            }
            g.setColour (kBodyText);
            g.setFont (zh_ ? chineseFont (15.f) : labelFont (15.f));
            g.drawFittedText (message_, r, juce::Justification::topLeft, 8, .93f);
        }
        void resized() override
        {
            auto row = card().reduced (20, 16).removeFromBottom (30);
            const bool withWheel = wheel_ && wheel_->isVisible();
            if (withWheel)
            {
                wheel_->setBounds (row.removeFromRight (152));
                row.removeFromRight (8);
            }
            if (accept_->isVisible())
            {
                accept_->setBounds (row.removeFromRight (withWheel ? 130 : 156));
                row.removeFromRight (8);
            }
            cancel_.setBounds (row.removeFromRight (84));
            if (export_ && export_->isVisible()) export_->setBounds (row.removeFromLeft (174));
        }
        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::escapeKey) { dismiss(); return true; }
            return false;
        }
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! card().contains (e.getPosition())) dismiss();
        }
        void dismiss() { ++ticket_; setVisible (false); }

    private:
        juce::String tr (const char* en, const char* zh) const
        {
            return juce::String::fromUTF8 (zh_ ? zh : en);
        }
        juce::Rectangle<int> card() const
        {
            return getLocalBounds().withSizeKeepingCentre (juce::jmin (wide() ? 628 : 504, getWidth() - 16),
                                                           accept_->isVisible() ? (wide() ? 242 : 212) + 19 * extraLines_ : 152);
        }
        bool wide() const { return ! loss_.isEmpty(); }
        static juce::Font chineseFont (float height)
        {
           #if JUCE_MAC
            return juce::Font (juce::FontOptions ("PingFang SC", height, juce::Font::plain));
           #else
            return juce::Font (juce::FontOptions ("Microsoft YaHei", height, juce::Font::plain));
           #endif
        }
        void changed()
        {
            error (tr ("PROJECT or the preset changed. Check both and try again.", "PROJECT 或预设已更改，请确认后重试。"));
        }
        void error (const juce::String& message)
        {
            ++ticket_;
            title_ = tr ("DEMO not copied", "未复制 DEMO");
            loss_.clear();
            message_ = message;
            show (false);
        }
        void show (bool confirm)
        {
            accept_->setVisible (confirm);
            if (export_) export_->setVisible (confirm);
            if (wheel_) wheel_->setVisible (confirm);
            cancel_.setButtonText (confirm ? tr ("Cancel", "取消") : tr ("Close", "关闭"));
            setName (title_ + "\n" + message_ + (loss_.isEmpty() ? juce::String() : "\n" + loss_));
            resized();
            setVisible (true);
            toFront (false);
            if (isShowing()) grabKeyboardFocus();
            repaint();
        }
        Processor& proc_;
        std::uint64_t ticket_ = 0;
        juce::String title_, message_, loss_;
        void resetAccept (bool secondary = false)
        {
            if (zh_ || secondary)
            {
                accept_ = std::make_unique<juce::TextButton>();
                accept_->setColour (juce::TextButton::buttonColourId, kAccentOsc.base);
                accept_->setColour (juce::TextButton::textColourOffId, ostheme::inkOn (kAccentOsc.base, juce::Colours::black));
            }
            else accept_ = std::make_unique<ProjectDemoSave::Action> ("Copy to PROJECT");
            accept_->setComponentID ("rollDemoCopyConfirm");
            addAndMakeVisible (*accept_);
        }
        bool zh_ = false;
        int extraLines_ = 0;
        std::unique_ptr<juce::TextButton> accept_, export_, wheel_;
        juce::TextButton cancel_ { "Cancel" };
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DemoProjectCopy)
    };
}
