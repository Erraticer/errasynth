#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "ErraSynthTheme.h"
#include "PluginProcessor.h"
#include "wasm_module_chain.h"

// ============================================================================
//  USER MODULES — the tab where a patch can be extended with DSP the engine did
//  not ship with.
//
//  This page is deliberately a bench rather than a product surface: load a
//  .wasm, turn its knobs, hear it.  It exists so the audio path can be checked
//  by ear for the things assertions cannot check — that a knob changes the
//  sound, that a module added while a note is held does not click, that an
//  unloaded module leaves the dry signal exactly as it found it.
//
//  It is header-only like every other page here, and follows the same two rules
//  the rest of this UI does:
//
//  · Nothing caches engine state.  Every knob reads the module on repaint and
//    writes straight through on drag.  A module removed on another thread
//    therefore shows up as a card that disappears, not as a knob pointing at
//    freed memory.
//
//  · Cards are rebuilt wholesale rather than patched.  collectGarbage() frees
//    modules on the message thread, the cards hold raw pointers to them, and
//    both run on that same thread — so rebuilding whenever the module count
//    changes is enough to keep every pointer honest, with no lock on this side.
// ============================================================================
namespace osui
{
    class UserModulesPage : public juce::Component,
                            private juce::Timer
    {
    public:
        explicit UserModulesPage (ErraSynthAudioProcessor& proc)
            : proc_ (proc)
        {
            setOpaque (true);

            loadButton_.onClick = [this] { loadModuleViaChooser(); };
            addAndMakeVisible (loadButton_);

            // collectGarbage() is what actually frees a removed module (after the
            // audio thread has confirmed it detached).  Exposing it here means a
            // failed load can be retried without waiting for the next timer tick.
            collectButton_.onClick = [this]
            {
                if (auto* c = chain())
                    c->collectGarbage();
                rebuild();
            };
            addAndMakeVisible (collectButton_);

            status_.setFont (osui::labelFont (10.5f));
            status_.setColour (juce::Label::textColourId, osui::kBodyText);
            status_.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (status_);

            hint_.setFont (osui::labelFont (10.5f));
            hint_.setColour (juce::Label::textColourId, osui::kBodyText.withAlpha (0.7f));
            hint_.setJustificationType (juce::Justification::centredLeft);
            hint_.setText ("Modules are mono-in/stereo-out DSP compiled from Faust to wasm. "
                           "They run after the effect chain and before the output decimator, "
                           "so they see the oversampled signal.",
                           juce::dontSendNotification);
            addAndMakeVisible (hint_);

            empty_.setFont (osui::labelFont (12.0f));
            empty_.setColour (juce::Label::textColourId, osui::kBodyText.withAlpha (0.5f));
            empty_.setJustificationType (juce::Justification::centred);
            empty_.setText ("No user modules loaded.  Use LOAD .WASM to add one.", juce::dontSendNotification);
            content_.addAndMakeVisible (empty_);

            viewport_.setViewedComponent (&content_, false);
            viewport_.setScrollBarsShown (true, false);
            viewport_.setColour (juce::ScrollBar::thumbColourId, osui::kBody.withAlpha (0.4f));
            addAndMakeVisible (viewport_);

            rebuild();
            startTimerHz (12);
        }

        ~UserModulesPage() override { stopTimer(); }

        // ---- layout -----------------------------------------------------------

        int contentHeight() const
        {
            int h = metrics::kPanelGap;
            for (auto& card : cards_)
                h += card->getHeight() + metrics::kPanelGap;
            return juce::jmax (180, h);
        }

        void resized() override
        {
            auto area = getLocalBounds().reduced (10, 8);

            auto top = area.removeFromTop (26);
            loadButton_.setBounds (top.removeFromLeft (120).reduced (0, 2));
            collectButton_.setBounds (top.removeFromRight (90).reduced (0, 2));
            status_.setBounds (top.reduced (8, 0));

            area.removeFromTop (4);
            hint_.setBounds (area.removeFromTop (18));
            area.removeFromTop (6);

            viewport_.setBounds (area);
            content_.setSize (juce::jmax (100, viewport_.getMaximumVisibleWidth()), contentHeight());

            // lay the cards out inside the (possibly wider) content component
            auto inner = content_.getLocalBounds().reduced (2);
            if (cards_.empty())
            {
                empty_.setBounds (inner);
            }
            else
            {
                empty_.setBounds ({});
                for (auto& card : cards_)
                    card->setBounds (inner.removeFromTop (card->getHeight())
                                          .withTrimmedBottom (metrics::kPanelGap));
            }
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (osui::kPageBg);
        }

    private:
        // ---- one loaded module -------------------------------------------------
        class ModuleCard : public juce::Component
        {
        public:
            ModuleCard (errasynth::UserModuleHost& host, std::function<void (int)> onRemove)
                : host_ (host), onRemove_ (std::move (onRemove)), id_ (host.id())
            {
                const auto& info = host_.info();
                title_.setText (juce::String (info.name.empty() ? "user module" : info.name)
                                    + "   #" + juce::String (id_)
                                    + "   " + juce::String ((int) host_.numParameters()) + " params",
                                juce::dontSendNotification);
                title_.setFont (osui::valueFont (11.0f));
                title_.setColour (juce::Label::textColourId, osui::kHeadingText);
                title_.setJustificationType (juce::Justification::centredLeft);
                addAndMakeVisible (title_);

                remove_.setButtonText ("REMOVE");
                remove_.onClick = [this] { if (onRemove_) onRemove_ (id_); };
                addAndMakeVisible (remove_);

                // One rotary per Faust UI parameter.  Colours are left at the
                // LookAndFeel's; this page has no accent of its own and inventing
                // one would imply a category the module does not have.
                for (int i = 0; i < host_.numParameters(); ++i)
                {
                    const auto& p = host_.parameterInfo (i);

                    auto knob = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                                juce::Slider::NoTextBox);
                    knob->setRange ((double) p.min, (double) p.max, (double) juce::jmax (1e-6f, p.step));
                    knob->setValue ((double) host_.pendingValue (i), juce::dontSendNotification);
                    knob->setDoubleClickReturnValue (true, (double) p.init);
                    knob->setTooltip (juce::String (p.label.empty() ? p.address : p.label)
                                          + "   [" + juce::String (p.min, 3) + " .. " + juce::String (p.max, 3) + "]");

                    const int index = i;
                    knob->onValueChange = [this, index, knobPtr = knob.get()]
                    {
                        host_.setParameter (index, (float) knobPtr->getValue());
                    };
                    addAndMakeVisible (*knob);
                    knobs_.push_back (std::move (knob));

                    auto caption = std::make_unique<juce::Label>();
                    caption->setText (juce::String (p.label.empty() ? p.address : p.label), juce::dontSendNotification);
                    caption->setFont (osui::labelFont (9.5f));
                    caption->setColour (juce::Label::textColourId, osui::kBodyText.withAlpha (0.8f));
                    caption->setJustificationType (juce::Justification::centred);
                    addAndMakeVisible (*caption);
                    captions_.push_back (std::move (caption));
                }
            }

            void resized() override
            {
                auto area = getLocalBounds().reduced (8, 6);

                auto header = area.removeFromTop (18);
                remove_.setBounds (header.removeFromRight (72).reduced (0, 1));
                title_.setBounds (header);

                if (knobs_.empty())
                    return;

                area.removeFromTop (4);
                const int n = (int) knobs_.size();
                const int cellW = juce::jlimit (56, 86, area.getWidth() / juce::jmax (1, n));
                int x = area.getX();
                for (int i = 0; i < n; ++i)
                {
                    auto cell = juce::Rectangle<int> (x, area.getY(), cellW, area.getHeight());
                    knobs_[(size_t) i]->setBounds (cell.removeFromTop (cell.getHeight() - 12).reduced (6, 2));
                    captions_[(size_t) i]->setBounds (cell);
                    x += cellW;
                }
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (osui::kWidgetBg);
                g.fillRoundedRectangle (r, 5.0f);

                // A removed module is still draining its fade, so say so rather
                // than leaving a card that looks live but is silent.
                g.setColour (host_.isRemoveRequested() ? juce::Colour (0xffe64a19)
                                                       : osui::kBody.withAlpha (0.35f));
                g.drawRoundedRectangle (r, 5.0f, 1.0f);
            }

            // Called on the page's timer.  dontSendNotification, or every tick
            // would look like the user turning a knob.
            void syncFromEngine()
            {
                for (int i = 0; i < (int) knobs_.size(); ++i)
                {
                    const float v = host_.pendingValue (i);
                    if (std::abs ((float) knobs_[(size_t) i]->getValue() - v) > 1e-6f)
                        knobs_[(size_t) i]->setValue ((double) v, juce::dontSendNotification);
                }
            }

            int moduleId() const { return id_; }

            // Comfortably fits a header row plus one row of knobs and captions.
            static constexpr int kCardHeight = 96;

        private:
            errasynth::UserModuleHost& host_;
            std::function<void (int)>  onRemove_;
            int                        id_ = -1;

            juce::TextButton remove_;
            juce::Label      title_;
            std::vector<std::unique_ptr<juce::Slider>> knobs_;
            std::vector<std::unique_ptr<juce::Label>>  captions_;
        };

        // -----------------------------------------------------------------------
        errasynth::WasmModuleChain* chain() const
        {
            return proc_.getUserModuleChain();
        }

        void timerCallback() override
        {
            auto* c = chain();

            // A module can leave the chain without this page asking (it faded out
            // after a REMOVE, or collectGarbage() ran).  Owned count is the cheap
            // signal; when it moves, every card is rebuilt.
            const int owned = (c != nullptr) ? c->ownedModuleCount() : 0;
            if (owned != lastOwnedCount_)
            {
                rebuild();
                return;
            }

            for (auto& card : cards_)
                card->syncFromEngine();

            if (c != nullptr)
                status_.setText (juce::String (c->describe()), juce::dontSendNotification);
        }

        void rebuild()
        {
            cards_.clear();
            content_.removeAllChildren();
            content_.addAndMakeVisible (empty_);

            auto* c = chain();
            lastOwnedCount_ = (c != nullptr) ? c->ownedModuleCount() : 0;

            if (c != nullptr)
            {
                for (auto& entry : c->modules())
                {
                    auto card = std::make_unique<ModuleCard> (
                        *entry.second, [this] (int id)
                        {
                            if (auto* ch = chain())
                                ch->removeModule (id);
                            rebuild();
                        });
                    card->setSize (juce::jmax (100, viewport_.getMaximumVisibleWidth()), ModuleCard::kCardHeight);
                    content_.addAndMakeVisible (*card);
                    cards_.push_back (std::move (card));
                }
                status_.setText (juce::String (c->describe()), juce::dontSendNotification);
            }
            else
            {
                status_.setText ("audio engine not ready", juce::dontSendNotification);
            }

            resized();
            repaint();
        }

        void loadModuleViaChooser()
        {
            auto* c = chain();
            if (c == nullptr)
            {
                status_.setText ("engine not ready - cannot load yet", juce::dontSendNotification);
                return;
            }

            chooser_ = std::make_unique<juce::FileChooser> (
                "Load a user module (.wasm beside .json)",
                juce::File::getSpecialLocation (juce::File::userHomeDirectory),
                "*.wasm");

            chooser_->launchAsync (juce::FileBrowserComponent::openMode |
                                   juce::FileBrowserComponent::canSelectFiles,
                                   [this] (const juce::FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == juce::File())
                    return;

                // The metadata JSON is not optional: without it the DSP state
                // size is unknown and the memory layout cannot be laid out
                // safely.  Same directory, same stem, as Faust emits them.
                auto json = file.withFileExtension ("json");
                if (!json.existsAsFile())
                {
                    status_.setText ("missing metadata: " + json.getFileName(), juce::dontSendNotification);
                    return;
                }

                auto host = std::make_unique<errasynth::UserModuleHost>();
                if (!host->loadFromFile (file.getFullPathName().toStdString(),
                                         json.getFullPathName().toStdString()))
                {
                    status_.setText ("load failed: " + juce::String (host->lastError()),
                                     juce::dontSendNotification);
                    return;
                }

                auto* c2 = chain();
                const int id = (c2 != nullptr) ? c2->addModule (std::move (host)) : -1;
                if (id < 0)
                    status_.setText ("add failed: " + juce::String (c2 ? c2->lastError() : "no chain"),
                                     juce::dontSendNotification);
                else
                    status_.setText ("added module #" + juce::String (id), juce::dontSendNotification);

                rebuild();
            });
        }

        ErraSynthAudioProcessor& proc_;

        juce::Viewport  viewport_;
        juce::Component content_;

        juce::TextButton loadButton_    { "LOAD .WASM" };
        juce::TextButton collectButton_ { "COLLECT" };
        juce::Label      status_;
        juce::Label      hint_;
        juce::Label      empty_;

        std::unique_ptr<juce::FileChooser> chooser_;
        std::vector<std::unique_ptr<ModuleCard>> cards_;
        int lastOwnedCount_ = -1;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UserModulesPage)
    };
}
