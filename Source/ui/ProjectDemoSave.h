#pragma once
#include "../PluginProcessor.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include <memory>

namespace osui
{
    // The ordinary preset save and MIDI drag remain separate. Only this
    // explicit action may put the PROJECT phrase into a new preset.
    class ProjectDemoSave final : public juce::Component
    {
    public:
        class Action final : public juce::TextButton
        {
        public:
            explicit Action (const juce::String& text) : juce::TextButton (text) {}
            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                ostheme::SectionScope scope (*this);
                auto face = juce::Colour (kAccentOsc.base);
                if (down) face = face.darker (.14f);
                else if (over || hasKeyboardFocus (false)) face = face.brighter (.1f);
                neu::raised (g, getLocalBounds().toFloat().reduced (.5f), 4.f, face, down ? .3f : .65f);
                g.setColour (ostheme::inkOn (face, juce::Colours::black));
                g.setFont (valueFont (13.f));
                g.drawText (getButtonText(), getLocalBounds().reduced (4, 0), juce::Justification::centred);
            }
        };

    private:
        struct Buttons
        {
            bool active = true;
            bool awaitingResult = false;
            Action choose { juce::String::fromUTF8 ("Choose file…") };
            juce::TextButton cancel { "Cancel" };
        };

        template <typename Callback>
        auto forThisPrompt (Callback callback)
        {
            return [safe = juce::Component::SafePointer<ProjectDemoSave> (this),
                    weak = std::weak_ptr<Buttons> (buttons_), callback] (auto&&... args)
            {
                const auto current = weak.lock();
                if (! current || ! current->active || ! safe || current != safe->buttons_ || ! safe->isVisible()) return;
                callback (args...);
                // A visibility listener can synchronously reopen from onClick.
                // Keep the executing button alive until its dispatch has returned.
                if (! safe || current != safe->buttons_)
                    juce::MessageManager::callAsync ([current] { juce::ignoreUnused (current); });
            };
        }

    public:
        explicit ProjectDemoSave (ErraSynthAudioProcessor& p) : proc_ (p)
        {
            setComponentID ("rollProjectSavePrompt");
            setWantsKeyboardFocus (true);
        }

        ~ProjectDemoSave() override { retire (true); }

        void open()
        {
            if (isVisible() || ! retire()) return;
            // Return posts a click to the button itself, not its current onClick.
            // Retire both targets even when the PROJECT revision hasn't changed.
            if (buttons_)
            {
                removeChildComponent (&buttons_->choose);
                removeChildComponent (&buttons_->cancel);
            }
            buttons_ = std::make_shared<Buttons>();
            buttons_->choose.setComponentID ("rollProjectSaveChoose");
            buttons_->cancel.setComponentID ("rollProjectSaveCancel");
            buttons_->choose.onClick = forThisPrompt ([this] { chooseFile(); });
            buttons_->cancel.onClick = forThisPrompt ([this] { dismiss(); });
            addAndMakeVisible (buttons_->choose);
            addAndMakeVisible (buttons_->cancel);
            refreshColours();
            revision_ = proc_.notePatternRevision();
            epoch_ = proc_.previewEditEpoch();
            const int count = proc_.notePattern().count;
            if (count == 0)
                show ("PROJECT is empty", "Add notes to PROJECT before saving a preset with MIDI.");
            else
                show ("Save preset + MIDI",
                      juce::String (count) + (count == 1 ? " PROJECT note" : " PROJECT notes")
                      + " will play as the DEMO in a new .errasynth file.\n"
                        "The copy keeps timing and velocity at one fixed tempo.\n"
                      + (proc_.notePattern().wheel.count
                          ? "It includes PROJECT CC1 at the original beat positions.\n"
                          : "It leaves out controllers and tempo changes.\n")
                      + "Anyone with the copy can export this MIDI.", true);
        }

        void refreshColours()
        {
            if (! buttons_) return;
            ostheme::skinColour (buttons_->cancel, juce::TextButton::buttonColourId, kWidgetBg);
            ostheme::skinColour (buttons_->cancel, juce::TextButton::textColourOffId, kHeadingText);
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
            g.drawFittedText (message_, r, juce::Justification::topLeft, 5, .92f);
        }

        void resized() override
        {
            if (! buttons_) return;
            auto row = card().reduced (20, 16).removeFromBottom (30);
            if (buttons_->choose.isVisible())
            {
                buttons_->choose.setBounds (row.removeFromRight (122));
                row.removeFromRight (8);
            }
            buttons_->cancel.setBounds (row.removeFromRight (84));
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

    private:
        juce::Rectangle<int> card() const
        {
            return getLocalBounds().withSizeKeepingCentre (juce::jmin (476, getWidth() - 16),
                                                            buttons_ && buttons_->choose.isVisible() ? 188 : 166);
        }

        // The native picker can pump messages while closing. Invalidate its
        // callbacks before releasing it, including before member destruction
        // when Component::SafePointer still points to this component.
        bool retire (bool destroying = false)
        {
            if (retiring_) return false;
            retiring_ = true;
            if (buttons_) buttons_->active = false;
            const juce::Component::SafePointer<ProjectDemoSave> safe (this);
            auto outgoing = std::move (chooser_);
            outgoing.reset();
            if (destroying || ! safe) return false;
            retiring_ = false;
            return true;
        }

        void dismiss()
        {
            if (retire()) setVisible (false);
        }

        void show (const juce::String& title, const juce::String& message, bool confirm = false)
        {
            const auto stillCurrent = [safe = juce::Component::SafePointer<ProjectDemoSave> (this),
                                       group = buttons_] { return group->active && safe && safe->buttons_ == group; };
            title_ = title;
            message_ = message;
            setName (title + ". " + message);
            if (! stillCurrent()) return;
            buttons_->choose.setVisible (confirm);
            if (! stillCurrent()) return;
            buttons_->cancel.setButtonText (confirm ? "Cancel" : "Close");
            if (! stillCurrent()) return;
            resized();
            if (! stillCurrent()) return;
            setVisible (true);
            if (! stillCurrent()) return;
            toFront (false);
            if (! stillCurrent()) return;
            if (isShowing()) grabKeyboardFocus();
            if (stillCurrent()) repaint();
        }

        void chooseFile()
        {
           #if ! ERRA_FX_ONLY
            if (chooser_ || ! isVisible() || ! buttons_->choose.isVisible()) return;
            if (revision_ != proc_.notePatternRevision() || epoch_ != proc_.previewEditEpoch())
                return show ("Copy not saved", "PROJECT or the sound changed. Check both and save again.");
            auto name = juce::File::createLegalFileName (proc_.engine().getPresetName()).trim();
            if (name.isEmpty() || name == "." || name == "..") name = "Patch";
            auto dir = proc_.lastPresetDir;
            if (! dir.isDirectory()) dir = ErraSynthAudioProcessor::erraSynthPresetsDir();
            const auto start = dir.getNonexistentChildFile (name + " Demo", ".errasynth", false);
            chooser_ = std::make_unique<juce::FileChooser> ("Save a new preset with PROJECT MIDI", start, "*.errasynth");
            buttons_->awaitingResult = true;
            chooser_->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                forThisPrompt ([this] (const juce::FileChooser& fc)
                {
                    if (! buttons_->awaitingResult || chooser_.get() != &fc) return;
                    // Consume once. Keep the chooser until the prompt retires,
                    // so its teardown cannot dispatch into a live result card.
                    buttons_->awaitingResult = false;
                    auto file = fc.getResult();
                    if (file == juce::File()) return dismiss();
                    if (file.getFileExtension().isEmpty()) file = file.withFileExtension ("errasynth");
                    const auto result = proc_.savePresetCopyWithProjectDemo (file, revision_, epoch_);
                    if (result.failed()) show ("Copy not saved", result.getErrorMessage());
                    else show ("Preset copy saved", file.getFileName()
                               + "\nOpen the copy to play its DEMO. Your current preset and PROJECT are unchanged.");
                }));
           #endif
        }

        ErraSynthAudioProcessor& proc_;
        std::shared_ptr<Buttons> buttons_;
        juce::String title_, message_;
        std::uint32_t revision_ = 0;
        std::uint64_t epoch_ = 0;
        bool retiring_ = false;
        std::unique_ptr<juce::FileChooser> chooser_;
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProjectDemoSave)
    };
}
