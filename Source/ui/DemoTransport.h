#pragma once
#include "../PluginProcessor.h"
#include "ErraSynthTheme.h"

namespace osui
{
    // One request per editor. The tabs only observe it; hiding/rebuilding a
    // page must neither drop its retry nor replay a previous click.
    class DemoTransport final : private juce::Timer
    {
        using Processor = ErraSynthAudioProcessor;
        using Data = std::shared_ptr<const Processor::PresetDemo>;
    public:
        explicit DemoTransport (Processor& p) : proc_ (p) {}
        ~DemoTransport() override { stopTimer(); }

        void toggle (Data data)
        {
            if (proc_.demoPreviewActive()) { stop (true); return; }
            if (! data || data != proc_.presetDemo()) return;
            stopTimer();
            ++requestId_;
            data_ = std::move (data);
            ticket_.reset();
            error_.clear();
            clickedAt_ = juce::Time::getMillisecondCounter();
            retries_ = 6;
            attempt();
        }

        // A release belongs only to the request made by that gesture.
        // Retries keep the same identity, even when the same SMF is replayed.
        std::uint64_t requestId() const { return requestId_; }
        bool requestedHere() const { return requested_; }

        void stop (bool manual = false)
        {
            stopTimer();
            ticket_.reset();
            ++requestId_;
            requested_ = false;
            data_.reset();
            error_.clear();
            if (proc_.demoPreviewActive()) proc_.stopDemoPreview (manual);
        }

        juce::String status() const
        {
            if (error_.isNotEmpty() && juce::Time::getMillisecondCounter() - clickedAt_ < 5000
                && data_ == proc_.presetDemo() && ! proc_.demoPreviewActive())
                return error_;
            return proc_.demoPreviewStatus();
        }

        static float fraction (const Processor::PresetDemo& data, double ppq)
        {
            return juce::jlimit (0.f, 1.f, (float) (ppq / data.pattern.patternLengthPpq()));
        }

    private:
        void attempt()
        {
            const auto result = proc_.tryStartLiveDemoPreview (data_, ticket_, error_);
            requested_ = result == Processor::DemoStart::started || result == Processor::DemoStart::retry;
            if (result != Processor::DemoStart::retry)
            {
                if (result != Processor::DemoStart::failed) error_.clear();
                ticket_.reset();
                return;
            }
            if (retries_-- > 0) startTimer (14);
            else timeout();
        }

        void timeout()
        {
            if (proc_.demoPreviewActive()) proc_.stopDemoPreview();
            ticket_.reset();
            error_ = "Instrument busy. Try again.";
        }

        void timerCallback() override
        {
            stopTimer();
            // The processor also checks ticket generation for preset changes
            // where two sounds share the same SMF and projection pointer.
            if (! proc_.demoPreviewActive() || data_ != proc_.presetDemo())
            {
                ticket_.reset();
                return;
            }
            if (juce::Time::getMillisecondCounter() - clickedAt_ >= 160) timeout();
            else attempt();
        }

        Processor& proc_;
        Data data_;
        std::optional<unsigned> ticket_;
        juce::String error_;
        juce::uint32 clickedAt_ = 0;
        bool requested_ = false;
        std::uint64_t requestId_ = 0;
        int retries_ = 0;
    };

    // Only STOP is actionable here. The lower edge follows the same PPQ as ROLL.
    class DemoStop final : public juce::Button
    {
    public:
        DemoStop() : juce::Button ("Stop demo")
        {
            setComponentID ("demoStop");
            setWantsKeyboardFocus (false);
            setMouseClickGrabsKeyboardFocus (false);
            setTooltip ("Stop the preset demo (Esc)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }
        void showProgress (float progress)
        {
            if (progress != progress_) { progress_ = progress; repaint(); }
        }
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            ostheme::SectionScope scope (*this);
            const auto accent = juce::Colour (kAccentOsc.base);
            auto box = getLocalBounds().toFloat().reduced (1.f, 1.f);
            g.setColour (accent.withAlpha (down ? .3f : over ? .22f : .12f));
            g.fillRoundedRectangle (box, 3.f);
            g.setColour (kHeadingText);
            g.fillRect (box.getX() + 6.f, box.getCentreY() - 4.f, 7.f, 7.f);
            g.setFont (valueFont (10.5f));
            g.drawText ("STOP", box.withTrimmedLeft (14.f).translated (0,-1), juce::Justification::centred);
            if (progress_ >= 0)
            {
                g.setColour (accent);
                g.fillRect (box.getX()+2, box.getBottom()-2.f, (box.getWidth()-4)*progress_, 2.f);
            }
        }
    private:
        float progress_ = -1;
    };
}
