#pragma once
#include "ProjectDemoSave.h"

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

        std::function<void (Snapshot)> onConfirmed;

        void open (Snapshot demo)
        {
            if (isVisible()) return;
            if (! demo || demo->pattern.count <= 0)
                return error ("There are no DEMO notes to copy.");
            if (demo != proc_.presetDemo())
                return changed();
            const auto& p = demo->pattern;
            if (p.count > p.kMaxNotes || p.length != p.clampedLength())
                return error ("This DEMO is too large for PROJECT.");
            // A short overlap in the source can disappear at 96 PPQ. Pair
            // by channel and examine completed intervals in end-time order.
            // An on before another track's off at the same tick is valid.
            int held[16 * 128] {}, finished[128] {}, pairs = 0;
            for (const auto& event : demo->events)
            {
                const int kind = event.status >> 4;
                if (kind != 8 && kind != 9) continue;
                if (event.key < 0 || event.key > 127)
                    return error ("A MIDI key is outside the PROJECT range.");
                auto& start = held[(event.status & 15) * 128 + event.key];
                if (kind == 9 && event.value)
                    start = event.tick + 1; // zero means no active note
                else if (start)
                {
                    if (event.tick < start)
                        return error ("A DEMO note has no duration. PROJECT was left unchanged.");
                    if (start - 1 < finished[event.key])
                        return error ("Notes of the same pitch overlap in the original MIDI.\n"
                                      "Use MIDI to export the original performance instead.");
                    finished[event.key] = event.tick;
                    start = 0;
                    ++pairs;
                }
            }
            if (pairs != p.count) return error ("The DEMO notes could not be matched safely.");
            int end[128] {};
            for (int i = 0; i < p.count; ++i)
            {
                const auto& n = p.notes[i];
                if (n.pitch < 0 || n.pitch > 127 || n.start < 0 || n.length < 1
                    || n.start > p.length - n.length)
                    return error ("These notes do not fit in the PROJECT loop.");
                // The SMF reader supplies notes in time order. A channel
                // merge or rounding to 96 PPQ can collide at the same key.
                if (n.start < end[n.pitch])
                    return error ("Notes of the same pitch overlap on the PROJECT grid.\n"
                                  "Use MIDI to export the original performance instead.");
                end[n.pitch] = n.start + n.length;
            }
            const auto revision = proc_.notePatternRevision();
            const auto owner = proc_.patternHistoryRevision();
            const auto sound = proc_.previewEditEpoch();
            const auto ticket = ++ticket_;
            const auto count = proc_.notePattern().count;
            const auto notes = juce::String (p.count) + (p.count == 1 ? " DEMO note" : " DEMO notes");
            title_ = count ? "Replace the PROJECT phrase?" : "Copy to PROJECT?";
            message_ = count ? juce::String ("Replace ") + juce::String (count)
                                + (count == 1 ? " PROJECT note with " : " PROJECT notes with ") + notes + "."
                             : "Copy " + notes + " to the editable piano roll.";
            message_ += "\nThe DEMO loop replaces the current loop and swing.\n"
                        "Velocities stay. Timing rounds to 1/96 of a beat.\n"
                        "PROJECT uses its own tempo. CC and pitch bends are omitted.\n"
                        "The original DEMO stays intact. You can undo this edit.";
            // A queued Button::triggerClick targets the component, not the
            // onClick captured at key-down. Never reuse a cancelled target.
            resetAccept();
            accept_->setButtonText (count ? "Replace PROJECT" : "Copy to PROJECT");
            accept_->onClick = [safe = juce::Component::SafePointer<DemoProjectCopy> (this),
                               ticket, revision, owner, sound, demo]
            {
                if (! safe || ticket != safe->ticket_ || ! safe->isVisible()
                    || ! safe->getParentComponent() || ! safe->getParentComponent()->isVisible()) return;
                auto& proc = safe->proc_;
                if (revision != proc.notePatternRevision() || owner != proc.patternHistoryRevision()
                    || sound != proc.previewEditEpoch() || demo != proc.presetDemo())
                    return safe->changed();
                safe->dismiss();
                if (safe && safe->onConfirmed) safe->onConfirmed (demo);
            };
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
            g.setFont (valueFont (16.f));
            g.drawText (title_, r.removeFromTop (24), juce::Justification::centredLeft);
            r.removeFromTop (7);
            r.removeFromBottom (38);
            g.setColour (kBodyText);
            g.setFont (labelFont (15.f));
            g.drawFittedText (message_, r, juce::Justification::topLeft, 6, .93f);
        }
        void resized() override
        {
            auto row = card().reduced (20, 16).removeFromBottom (30);
            if (accept_->isVisible())
            {
                accept_->setBounds (row.removeFromRight (156));
                row.removeFromRight (8);
            }
            cancel_.setBounds (row.removeFromRight (84));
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
        juce::Rectangle<int> card() const
        {
            return getLocalBounds().withSizeKeepingCentre (juce::jmin (504, getWidth() - 16),
                                                           accept_->isVisible() ? 212 : 152);
        }
        void changed() { error ("PROJECT or the preset changed. Check both and try again."); }
        void error (const juce::String& message)
        {
            ++ticket_;
            title_ = "DEMO not copied";
            message_ = message;
            show (false);
        }
        void show (bool confirm)
        {
            accept_->setVisible (confirm);
            cancel_.setButtonText (confirm ? "Cancel" : "Close");
            setName (title_ + ". " + message_);
            resized();
            setVisible (true);
            toFront (false);
            if (isShowing()) grabKeyboardFocus();
            repaint();
        }
        Processor& proc_;
        std::uint64_t ticket_ = 0;
        juce::String title_, message_;
        void resetAccept()
        {
            accept_ = std::make_unique<ProjectDemoSave::Action> ("Copy to PROJECT");
            accept_->setComponentID ("rollDemoCopyConfirm");
            addAndMakeVisible (*accept_);
        }
        std::unique_ptr<ProjectDemoSave::Action> accept_;
        juce::TextButton cancel_ { "Cancel" };
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DemoProjectCopy)
    };
}
