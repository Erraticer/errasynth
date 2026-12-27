#pragma once
#include "../PluginProcessor.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"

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

        explicit ProjectDemoSave (ErraSynthAudioProcessor& p) : proc_ (p)
        {
            setComponentID ("rollProjectSavePrompt");
            setWantsKeyboardFocus (true);
            choose_.setComponentID ("rollProjectSaveChoose");
            cancel_.setComponentID ("rollProjectSaveCancel");
            choose_.onClick = [this] { chooseFile(); };
            cancel_.onClick = [this] { dismiss(); };
            addAndMakeVisible (choose_);
            addAndMakeVisible (cancel_);
            refreshColours();
        }

        void open()
        {
            if (isVisible()) return;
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
                        "It leaves out controllers and tempo changes.\n"
                        "Anyone with the copy can export this MIDI.", true);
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
            g.drawFittedText (message_, r, juce::Justification::topLeft, 5, .92f);
        }

        void resized() override
        {
            auto row = card().reduced (20, 16).removeFromBottom (30);
            if (choose_.isVisible())
            {
                choose_.setBounds (row.removeFromRight (122));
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

    private:
        juce::Rectangle<int> card() const
        {
            return getLocalBounds().withSizeKeepingCentre (juce::jmin (476, getWidth() - 16),
                                                            choose_.isVisible() ? 188 : 166);
        }

        void dismiss()
        {
            setVisible (false);
            chooser_.reset();
        }

        void show (const juce::String& title, const juce::String& message, bool confirm = false)
        {
            title_ = title;
            message_ = message;
            setName (title + ". " + message);
            choose_.setVisible (confirm);
            cancel_.setButtonText (confirm ? "Cancel" : "Close");
            resized();
            setVisible (true);
            toFront (false);
            if (isShowing()) grabKeyboardFocus();
            repaint();
        }

        void chooseFile()
        {
           #if ! ERRA_FX_ONLY
            if (chooser_ || ! isVisible() || ! choose_.isVisible()) return;
            if (revision_ != proc_.notePatternRevision() || epoch_ != proc_.previewEditEpoch())
                return show ("Copy not saved", "PROJECT or the sound changed. Check both and save again.");
            auto name = juce::File::createLegalFileName (proc_.engine().getPresetName()).trim();
            if (name.isEmpty() || name == "." || name == "..") name = "Patch";
            auto dir = proc_.lastPresetDir;
            if (! dir.isDirectory()) dir = ErraSynthAudioProcessor::erraSynthPresetsDir();
            const auto start = dir.getNonexistentChildFile (name + " Demo", ".errasynth", false);
            chooser_ = std::make_unique<juce::FileChooser> ("Save a new preset with PROJECT MIDI", start, "*.errasynth");
            chooser_->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<ProjectDemoSave> (this)] (const juce::FileChooser& fc)
                {
                    if (! safe || ! safe->isVisible() || safe->chooser_.get() != &fc) return;
                    auto file = fc.getResult();
                    if (file == juce::File()) return safe->dismiss();
                    if (file.getFileExtension().isEmpty()) file = file.withFileExtension ("errasynth");
                    const auto result = safe->proc_.savePresetCopyWithProjectDemo (file, safe->revision_, safe->epoch_);
                    if (result.failed()) safe->show ("Copy not saved", result.getErrorMessage());
                    else safe->show ("Preset copy saved", file.getFileName()
                                     + "\nOpen the copy to play its DEMO. Your current preset and PROJECT are unchanged.");
                });
           #endif
        }

        ErraSynthAudioProcessor& proc_;
        Action choose_ { juce::String::fromUTF8 ("Choose file…") };
        juce::TextButton cancel_ { "Cancel" };
        juce::String title_, message_;
        std::uint32_t revision_ = 0;
        std::uint64_t epoch_ = 0;
        std::unique_ptr<juce::FileChooser> chooser_;
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProjectDemoSave)
    };
}
