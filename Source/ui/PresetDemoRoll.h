#pragma once
#include "ExportDialog.h"

#include "../PluginProcessor.h"
#include "../ExportFile.h"
#include "PianoRollParts.h"
#include "DemoTransport.h"
#include "ProjectDemoSave.h"
#include "UiSettings.h"
#include <memory>

namespace osui
{
    // A projection of the preset's SMF, deliberately separate from Grid:
    // no note entry, audition keys, selection, clipboard or project undo.
    class PresetDemoRoll final : public juce::Component
    {
        using Processor = ErraSynthAudioProcessor;
        using Snapshot = std::shared_ptr<const Processor::PresetDemo>;
        using Pattern = errasynth::NotePattern;

        class Play final : public juce::Button
        {
        public:
            Play() : juce::Button ("Preview demo") {}
            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                ostheme::SectionScope scope (*this);
                auto bg = juce::Colour (kAccentOsc.base);
                if (down) bg = bg.darker (.14f);
                else if (over) bg = bg.brighter (.09f);
                g.setColour (bg);
                g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0, 1), 4);
                g.setColour (ostheme::inkOn (bg, juce::Colours::white));
                const float y = getHeight() * .5f;
                if (getToggleState()) g.fillRect (14.f, y - 4, 8.f, 8.f);
                else
                {
                    juce::Path arrow;
                    arrow.addTriangle (13, y - 5, 13, y + 5, 22, y);
                    g.fillPath (arrow);
                }
                g.setFont (valueFont (11.5f));
                g.drawText (getToggleState() ? "STOP" : "PREVIEW", getLocalBounds().withTrimmedLeft (28),
                            juce::Justification::centredLeft, false);
            }
        };

        class Export final : public juce::Component, public juce::SettableTooltipClient
        {
        public:
            explicit Export (PresetDemoRoll& parent) : roll (parent)
            {
                setComponentID ("rollDemoMidi");
                setTooltip ("Drag the original MIDI to your DAW, or click to save it with tempo and controllers.");
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope scope (*this);
                neu::raised (g, getLocalBounds().toFloat(), 4.f, isMouseOver() ? kHeadingBg : kWidgetBg, .8f);
                g.setColour (kHeadingText);
                g.setFont (valueFont (11.5f));
                g.drawText ("MIDI", getLocalBounds(), juce::Justification::centred);
            }

            void mouseEnter (const juce::MouseEvent&) override { repaint(); }
            void mouseExit (const juce::MouseEvent&) override { repaint(); }
            void mouseDown (const juce::MouseEvent& e) override
            {
                stem = roll.stem_;
                held = e.mods.isLeftButtonDown() && ! e.mods.isPopupMenu() ? roll.data_ : Snapshot {};
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (! held || e.getDistanceFromDragStart() < 5) return;
                auto snapshot = std::move (held);
                const auto dir = Processor::generatedMidiDir();
                if (dir.createDirectory().failed()) { roll.fail ("Cannot create the MIDI folder."); return; }
                auto file = dir.getNonexistentChildFile (stem, ".mid", false);
                if (! roll.write (file, snapshot)) return;
                if (! juce::DragAndDropContainer::performExternalDragDropOfFiles ({file.getFullPathName()}, false, this))
                    roll.fail ("Drag unavailable. Click MIDI to save.");
            }

            void mouseUp (const juce::MouseEvent&) override
            {
                if (held) roll.save (std::move (held), stem);
            }
        private:
            PresetDemoRoll& roll;
            Snapshot held;
            juce::String stem;
        };

    public:
        std::function<void (Snapshot)> onCopy;

        explicit PresetDemoRoll (Processor& p, std::shared_ptr<DemoTransport> transport = {})
            : proc_ (p), transport_ (transport ? std::move (transport) : std::make_shared<DemoTransport> (p))
        {
            setComponentID ("rollDemoGrid");
            setWantsKeyboardFocus (true);
            play_.setWantsKeyboardFocus (false);
            play_.setMouseClickGrabsKeyboardFocus (false);
            play_.setComponentID ("rollDemoPlay");
            play_.setTooltip ("Preview this phrase once, independently of host transport and loop length.");
            play_.onClick = [this]
            {
                if (! isVisible() || ! getParentComponent() || ! getParentComponent()->isVisible()) return;
                error_.clear();
                transport_->toggle (data_);
                poll();
            };
            addAndMakeVisible (play_);
            addAndMakeVisible (midi_);
            copy_.setComponentID ("rollDemoCopy");
            copy_.setTooltip ("Copy the DEMO notes and velocities to PROJECT for editing.");
            copy_.onClick = [this]
            {
                if (isVisible() && onCopy) onCopy (data_);
            };
            addAndMakeVisible (copy_);
        }

        ~PresetDemoRoll() override
        {
            // Native dialog teardown can pump events while SafePointer still resolves.
            retiring_ = true;
            chooser_.reset();
        }

        void saveOriginal (Snapshot snap) { save (std::move (snap), stem_); }

        void stopPreview() { transport_->stop(); poll(); }

        bool refresh()
        {
            const auto next = proc_.presetDemo();
            if (data_ == next) return false;
            data_ = next;
            stem_ = data_ ? juce::File::createLegalFileName (proc_.getProgramName (0)).trim() : juce::String();
            if (stem_.isEmpty() || stem_ == "." || stem_ == "..") stem_ = "Demo";
            error_.clear();
            status_.clear();
            ppq_ = -1;
            repaint();
            return true;
        }

        // Do not re-encode the 96 PPQ projection. Tempo changes, controllers
        // and the original track boundaries live only in the SMF bytes.
        static bool writeMidi (const juce::File& dest, const Snapshot& snap,
                               errasynth::exportfile::Policy mode = errasynth::exportfile::Policy::createNew)
        {
            return snap && errasynth::exportfile::writeBytes (dest, snap->smf.getData(), snap->smf.getSize(), mode);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key.isKeyCode (juce::KeyPress::deleteKey) || key.isKeyCode (juce::KeyPress::backspaceKey)) return true;
            if (! key.getModifiers().isCommandDown()) return false;
            int code = key.getKeyCode();
            if (code >= 1 && code <= 26) code += 'A' - 1;
            if (code >= 'a' && code <= 'z') code -= 'a' - 'A';
            return code == 'Z' || code == 'Y' || code == 'V' || code == 'X' || code == 'A' || code == 'C';
        }

        bool available() const { return data_ != nullptr; }

        void poll()
        {
            if (! data_) return;
            const bool busy = proc_.demoPreviewActive();
            if (busy != play_.getToggleState())
            {
                play_.setToggleState (busy, juce::dontSendNotification);
                play_.setName (busy ? "Stop demo" : "Preview demo");
                // JUCE exposes the button text to assistive clients, independently of its name.
                play_.setButtonText (play_.getName());
                play_.setTooltip (busy ? "Stop demo (Esc)"
                                       : "Preview this phrase once, independently of host transport and loop length.");
                if (auto* handler = play_.getAccessibilityHandler())
                    handler->notifyAccessibilityEvent (juce::AccessibilityEvent::titleChanged);
            }
            const auto current = busy || error_.isEmpty() ? transport_->status() : error_;
            if (current != status_)
            {
                status_ = current;
                repaint (0, 0, getWidth(), 40);
            }
            const auto pos = busy ? proc_.demoPreviewPpq() : -1.;
            if (pos != ppq_)
            {
                if (ppq_ >= 0) repaint (head (ppq_) - 2, 46, 6, getHeight());
                ppq_ = pos;
                if (ppq_ >= 0) repaint (head (ppq_) - 2, 46, 6, getHeight());
            }
        }

        void resized() override
        {
            auto bar = getLocalBounds().removeFromTop (40).reduced (6);
            midi_.setBounds (bar.removeFromRight (64).reduced (0, 2));
            bar.removeFromRight (10);
            play_.setBounds (bar.removeFromRight (96));
            bar.removeFromRight (10);
            copy_.setBounds (bar.removeFromRight (154));
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope scope (*this);
            const auto snap = data_;
            if (! snap || getWidth() < 150 || getHeight() < 100) return;
            const auto& pat = snap->pattern;
            auto bar = getLocalBounds().removeFromTop (40).withTrimmedLeft (180).withRight (copy_.getX() - 10);
            g.setColour (kBodyText);
            g.setFont (! error_.isEmpty() && UiSettings::get().factLanguage() == "zh"
                           ? juce::Font (juce::FontOptions (12.f)) : labelFont (12.f));
            const auto info = juce::String (snap->bpm, 1) + " BPM     " + juce::String (snap->seconds, 1) + " s     READ ONLY";
            g.drawText (status_.isEmpty() ? info : status_, bar, juce::Justification::centredLeft);
            const int top = 68, h = getHeight() - top, w = getWidth() - 46;
            const int len = pat.clampedLength();
            auto x = [=] (int t) { return 46 + juce::roundToInt (double (w) * t / len); };
            g.setColour (kHeadingBg);
            g.fillRect (0, 46, getWidth(), 20);
            g.setColour (kPlotBg);
            g.fillRect (0, top, getWidth(), h);
            int lo = 127, hi = 0;
            for (int i = 0; i < pat.count; ++i)
            {
                lo = juce::jmin (lo, pat.notes[i].pitch);
                hi = juce::jmax (hi, pat.notes[i].pitch);
            }
            const int rows = juce::jmin (128, juce::jmax (hi - lo + 5, h / 14, 1));
            const int first = juce::jlimit (rows - 1, 127, (lo + hi + rows) / 2);
            auto y = [=] (int k) { return top + (first - k) * h / rows; };
            g.setFont (valueFont (9.5f));
            for (int k = first; k > first - rows; --k)
            {
                const bool black = juce::MidiMessage::isMidiNoteBlack (k);
                const int height = y (k - 1) - y (k);
                g.setColour (black ? kKeyBlack : kKeyWhite);
                g.fillRect (2, y (k), 42, juce::jmax (1, height - 1));
                if (! (k % 12) && height >= 9)
                {
                    g.setColour (ostheme::inkOn (kKeyWhite, juce::Colours::black));
                    g.drawText (roll::noteNameOf (k), 1, y (k), 40, height, juce::Justification::centredRight);
                }
                if (black)
                {
                    g.setColour (ostheme::inkOn (kPlotBg, juce::Colours::black, .09f));
                    g.fillRect (46, y (k), w, height);
                }
                g.setColour (kBody.withAlpha (.15f));
                g.fillRect (46, y (k), w, 1);
            }
            int step = Pattern::kTicksPerStep;
            while (double (step) * w / len < 8) step *= 2;
            for (int t = 0; t < len; t += step)
            {
                const bool measure = t % Pattern::kTicksPerBar == 0;
                g.setColour (kBodyText.withAlpha (measure ? .34f : t % Pattern::kPpq == 0 ? .17f : .07f));
                g.fillRect (x (t), top, 1, h);
                if (measure)
                {
                    g.setColour (kHeadingText);
                    g.drawText (juce::String (1 + t / Pattern::kTicksPerBar), x (t) + 3, 46, 36, 20,
                                juce::Justification::centredLeft);
                }
            }
            for (int i = 0; i < pat.count; ++i)
            {
                const auto& n = pat.notes[i];
                auto box = juce::Rectangle<int> (x (n.start), y (n.pitch) + 1,
                    juce::jmax (2, x (n.start + n.length) - x (n.start) - 1),
                    juce::jmax (2, y (n.pitch - 1) - y (n.pitch) - 2));
                if (! g.clipRegionIntersects (box)) continue;
                g.setColour (kAccentOsc.base);
                g.fillRoundedRectangle (box.toFloat(), 2);
                g.setColour (ostheme::inkOn (kAccentOsc.base, juce::Colours::white, .32f));
                g.fillRect (box.removeFromTop (juce::jmin (3, box.getHeight() / 4)));
                if (box.getWidth() >= 25 && box.getHeight() >= 9)
                {
                    g.setColour (ostheme::inkOn (kAccentOsc.base, juce::Colours::white));
                    g.drawText (roll::noteNameOf (n.pitch), box.withTrimmedLeft (3), juce::Justification::centredLeft);
                }
            }
            if (ppq_ >= 0)
            {
                g.setColour (kAccentLfo.base);
                g.fillRect (head (ppq_), 46, 2, getHeight() - 46);
            }
        }

    private:
        int head (double pos) const
        {
            const double f = juce::jlimit (0., 1., pos * Pattern::kPpq / data_->pattern.clampedLength());
            return 46 + juce::roundToInt (f * (getWidth() - 48));
        }
        void fail (juce::String message)
        {
            error_ = std::move (message);
            poll();
        }
        static juce::String text (const char* en, const char* zh)
        {
            return juce::String::fromUTF8 (UiSettings::get().factLanguage() == "zh" ? zh : en);
        }
        bool write (const juce::File& file, const Snapshot& snap,
                    errasynth::exportfile::Policy mode = errasynth::exportfile::Policy::createNew)
        {
            if (writeMidi (file, snap, mode))
                return true;
            fail (text ("Could not write MIDI.", "无法写入 MIDI 文件。"));
            return false;
        }
        bool current (const Snapshot& snap)
        {
            if (snap && snap == data_ && snap == proc_.presetDemo()) return true;
            fail (text ("DEMO changed. MIDI not saved.", "DEMO 已更改，未保存 MIDI。"));
            return false;
        }
        void save (Snapshot snap, juce::String stem)
        {
            if (retiring_ || choosing_ || ! current (snap)) return;
            juce::Component::SafePointer<PresetDemoRoll> safe (this);
            choosing_ = true;
            chooser_.reset();
            if (! safe) return;
            error_.clear();
            chooser_ = std::make_unique<juce::FileChooser> (text ("Save original DEMO MIDI", "保存原始 DEMO MIDI"),
                Processor::generatedMidiDir().getChildFile (stem + ".mid"), "*.mid;*.midi");
            chooser_->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe, snap] (const juce::FileChooser& c)
                {
                    if (! safe || safe->retiring_ || ! safe->choosing_ || safe->chooser_.get() != &c) return;
                    safe->choosing_ = false;
                    const auto file = c.getResult();
                    if (file == juce::File() || ! safe->current (snap)) return;
                    confirmExport (*safe, file, "mid;midi", [safe, snap, file, chooser = &c] (auto mode)
                    {
                        if (! safe || safe->retiring_ || safe->chooser_.get() != chooser || ! safe->current (snap)) return;
                        const auto dest = errasynth::exportfile::midiDestination (file, mode);
                        if (dest.file == juce::File{})
                            safe->fail (text ("Choose a .mid or .midi filename.", "请选择 .mid 或 .midi 文件名。"));
                        else safe->write (dest.file, snap, dest.mode);
                    });
                });
        }
        Processor& proc_;
        std::shared_ptr<DemoTransport> transport_;
        Snapshot data_;
        juce::String status_, error_, stem_;
        double ppq_ = -1;
        Play play_;
        ProjectDemoSave::Action copy_ { juce::String::fromUTF8 ("Copy to PROJECT…") };
        Export midi_ { *this };
        bool choosing_ = false, retiring_ = false;
        std::unique_ptr<juce::FileChooser> chooser_;
    };
}
