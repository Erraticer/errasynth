#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "PluginProcessor.h"
#include "ControlCells.h"
#include "PanelLayouts.h"
#include "SerumTables.h"
#include "ErraSynthTheme.h"

// ============================================================================
//  The FX pedalboard.
//
//  The page used to be nine sub-tabs, one wide panel each, and the panel was
//  mostly air: a three-group layout spread over the full width reads as four
//  sparse stripes. This page instead puts the nine effects (plus FILTER FX,
//  which lives on the OSC page) into a pedal chain across the top - each
//  pedal a small module with an on/off LED - and spends the rest of the page
//  on one compact two-row card for whichever pedal is selected.
//
//  Dragging a pedal onto another slot really reorders the signal chain: the
//  engine already holds the chain order as the single parameter
//  "effect_chain_order" (a Lehmer code over the ten effects, see
//  serum_tables and vital's ReorderableEffectChain), so a drag just writes a
//  new code through setControlValue() like any other control. FILTER FX is
//  edited on the OSC page, so its pedal shows a signpost instead of a card
//  and cannot be dragged.
//
//  The order codec below mirrors vital::utils::encodeOrderToFloat /
//  decodeFloatToOrder exactly; the import path (FxpVitalFx) writes codes the
//  engine decodes with those, so this side has to agree to the bit.
// ============================================================================
namespace osui
{
namespace fxpedals
{
    inline int chainEffectIndex (const std::string& vitalName)
    {
        for (int i = 0; i < serum_tables::kNumVitalEffects; ++i)
            if (vitalName == serum_tables::kVitalEffects[i])
                return i;
        return -1;
    }

    inline float encodeChainOrder (const int* order, int size)
    {
        unsigned int code = 0;
        for (int i = 1; i < size; ++i)
        {
            int greater = 0;
            for (int j = 0; j < i; ++j)
                greater += order[i] < order[j] ? 1 : 0;
            code = code * (unsigned int) (i + 1) + (unsigned int) greater;
        }
        return (float) code;
    }

    inline void decodeChainOrder (int* order, float code, int size)
    {
        int c = (int) code;
        for (int i = 0; i < size; ++i)
            order[i] = i;
        for (int i = 0; i < size; ++i)
        {
            int remaining = size - i;
            int index = remaining - 1;
            int inversions = c % remaining;
            c /= remaining;
            int placement = order[index - inversions];
            for (int j = index - inversions; j < index; ++j)
                order[j] = order[j + 1];
            order[index] = placement;
        }
    }

    struct PedalSpec
    {
        const char* title;
        const char* vitalName;
        const char* prefix;
        Accent accent;
        Layout (*layout)();
        bool onOscPage;     // FILTER FX: edited on the OSC page, not here
    };

    inline const std::vector<PedalSpec>& pedalSpecs()
    {
        static const std::vector<PedalSpec> specs = {
            { "DIST",  "distortion",        "distortion_",        kAccentDistort, distortionLayout,        false },
            { "CHOR",  "chorus",            "chorus_",            kAccentFx,      chorusLayout,            false },
            { "FLAN",  "flanger",           "flanger_",           kAccentFx,      flangerLayout,           false },
            { "PHAS",  "phaser",            "phaser_",            kAccentFx,      phaserLayout,            false },
            { "COMP",  "compressor",        "compressor_",        kAccentComp,    compressorLayout,        false },
            { "EQ",    "eq",                "eq_",                kAccentEq,      equalizerLayout,         false },
            { "DELAY", "delay",             "delay_",             kAccentDelay,   delayLayout,             false },
            { "REV",   "reverb",            "reverb_",            kAccentReverb,  reverbLayout,            false },
            { "SHIFT", "frequency_shifter", "frequency_shifter_", kAccentFx,      frequencyShifterLayout,  false },
            { "F.FX",  "filter_fx",         "filter_fx_",         kAccentFx,      nullptr,                 true  },
        };
        return specs;
    }

    // Everything this page can reach - for the editor's claim ledger, so the
    // catch-all page does not offer a second copy of any of it.
    inline std::vector<std::string> claimedParams()
    {
        std::vector<std::string> out;
        for (const auto& spec : pedalSpecs())
        {
            if (spec.layout != nullptr)
                for (const auto& group : spec.layout())
                    for (const auto& name : group.params)
                        out.push_back (name);
            out.push_back (std::string (spec.prefix) + "on");
        }
        return out;
    }
}

    // ---- the LED ------------------------------------------------------------
    //  A pedal's power light is the effect's on/off control: click it and the
    //  effect leaves the sound, exactly like the switch the module panel used
    //  to carry. Drawn as a lamp because a full toggle switch does not fit a
    //  12px circle and reads wrong there anyway.
    class FxLed : public juce::Component,
                  public juce::SettableTooltipClient
    {
    public:
        FxLed (ErraSynthAudioProcessor& p, const std::string& onParam, juce::Colour accent)
            : proc_ (p), name_ (onParam), accent_ (accent)
        {
            if (const auto* d = detailsFor (name_))
                setTooltip (juce::String (d->display_name));
        }

        bool isOn() const { return on_; }

        void syncFromEngine()
        {
            const bool on = engineRawValue (proc_, name_) >= 0.5f;
            if (on == on_)
                return;
            on_ = on;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (1.5f);
            g.setColour (on_ ? accent_ : osui::kPageBg.brighter (0.10f));
            g.fillEllipse (r);
            g.setColour (accent_.withAlpha (on_ ? 0.9f : 0.30f));
            g.drawEllipse (r, 1.0f);
        }

        void mouseDown (const juce::MouseEvent&) override
        {
            on_ = ! on_;
            proc_.setControlValue (name_, on_ ? 1.0f : 0.0f);
            repaint();
        }

    private:
        ErraSynthAudioProcessor& proc_;
        std::string name_;
        juce::Colour accent_;
        bool on_ = true;
    };

    // ---- one pedal ----------------------------------------------------------
    //  No mouse handling of its own: the strip listens on every pedal and
    //  decides between a click (select) and a drag (reorder) from the gesture,
    //  which keeps the state machine in one place. The LED keeps its own click.
    class FxPedal : public juce::Component,
                    public juce::SettableTooltipClient
    {
    public:
        FxPedal (ErraSynthAudioProcessor& p, const fxpedals::PedalSpec& spec)
            : proc_ (p), spec_ (spec)
        {
            const std::string onParam = std::string (spec.prefix) + "on";
            if (hasEngineControl (p, onParam))
                led_ = std::make_unique<FxLed> (p, onParam, spec.accent.base);
            if (led_ != nullptr)
                addAndMakeVisible (*led_);

            name_.setText (spec.title, juce::dontSendNotification);
            name_.setJustificationType (juce::Justification::centred);
            name_.setColour (juce::Label::textColourId, osui::kHeadingText);
            name_.setFont (osui::labelFont (11.0f));
            name_.setMinimumHorizontalScale (0.5f);
            name_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (name_);

            setTooltip (juce::String (spec.title)
                        + (spec.onOscPage ? juce::String (" - edited on the OSC page")
                                          : juce::String (" - click to edit, drag to reorder")));
        }

        int effectIndex() const { return fxpedals::chainEffectIndex (spec_.vitalName); }
        bool draggable() const { return ! spec_.onOscPage; }
        void setSelected (bool s)
        {
            if (s == selected_)
                return;
            selected_ = s;
            repaint();
        }

        void syncFromEngine()
        {
            if (led_ != nullptr)
                led_->syncFromEngine();
            const bool on = led_ == nullptr || led_->isOn();
            if (on == on_)
                return;
            on_ = on;
            setAlpha (on_ ? 1.0f : 0.55f);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (full, 6.0f);
            g.setColour (spec_.accent.base.withAlpha (selected_ ? 0.95f : 0.35f));
            g.drawRoundedRectangle (full, 6.0f, selected_ ? 1.5f : 1.0f);

            // The footswitch is what makes the shape read as a pedal rather
            // than another chip.
            auto sw = juce::Rectangle<float> (20.0f, 14.0f)
                        .withCentre ({ full.getCentreX(), full.getBottom() - 15.0f });
            g.setColour (osui::kPageBg.brighter (0.12f));
            g.fillRoundedRectangle (sw, 6.0f);
            g.setColour (spec_.accent.base.withAlpha (0.40f));
            g.drawRoundedRectangle (sw, 6.0f, 0.8f);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            if (led_ != nullptr)
                led_->setBounds (juce::Rectangle<int> (12, 12).withX (r.getCentreX() - 6).withY (5));
            name_.setBounds (r.withTop (20).withHeight (18));
        }

    private:
        ErraSynthAudioProcessor& proc_;
        const fxpedals::PedalSpec& spec_;
        std::unique_ptr<FxLed> led_;
        juce::Label name_;
        bool selected_ = false;
        bool on_ = true;
    };

    // ---- the selected effect's compact card ---------------------------------
    //  Two rows of the same cells the panels use, so modulation rings, drop
    //  targets, tooltips and the readouts all behave identically. The rows
    //  come from the panel layouts this file shares with ParamPanel - the
    //  groups are flattened and the stack is cut into two rows at the group
    //  boundary nearest the halfway mark of the control count.
    class EffectCard : public juce::Component
    {
    public:
        EffectCard (ErraSynthAudioProcessor& p, const juce::String& title,
                    const Layout& layout, Accent accent)
            : proc_ (p), accent_ (accent)
        {
            title_.setText (title, juce::dontSendNotification);
            title_.setColour (juce::Label::textColourId, accent_.base);
            title_.setFont (osui::labelFont (13.0f));
            title_.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (title_);

            int total = 0;
            for (const auto& group : layout)
                total += (int) group.params.size();

            // Cut the flattened group stack into two rows at the boundary
            // whose two halves differ least - MIX alone on a row would give
            // one dial the whole page width.
            int bestSplit = 0;
            int bestDiff = -1;
            int acc = 0;
            for (size_t s = 0; s <= layout.size(); ++s)
            {
                const int diff = std::abs (acc - (total - acc));
                if (bestDiff < 0 || diff < bestDiff)
                {
                    bestDiff = diff;
                    bestSplit = (int) s;
                }
                if (s < layout.size())
                    acc += (int) layout[s].params.size();
            }
            // Both halves have to hold at least one group, or the empty half
            // would still claim its share of the card.
            bestSplit = juce::jlimit (1, (int) layout.size() - 1, bestSplit);

            rows_.emplace_back();
            for (size_t s = 0; s < layout.size(); ++s)
            {
                if ((int) s == bestSplit)
                    rows_.emplace_back();
                for (const auto& name : layout[s].params)
                    rows_.back().names.push_back (name);
            }

            for (auto& row : rows_)
                buildRow (row);
        }

        void syncFromEngine()
        {
            for (auto& row : rows_)
                for (auto& cell : row.cells)
                    cell.sync->syncFromEngine();
        }

        void setDropHintVisible (bool on)
        {
            for (auto& row : rows_)
                for (auto& cell : row.cells)
                    hint (cell.comp, on);
        }

        void setShowInMatrixHandler (const std::function<void()>& fn)
        {
            for (auto& row : rows_)
                for (auto& cell : row.cells)
                    matrix (cell.comp, fn);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            title_.setBounds (r.removeFromTop (24).reduced (8, 0));

            int content = 0;
            for (auto& row : rows_)
                content += (int) row.cells.size();
            if (content == 0)
                return;

            // A row that took the full card gave each dial 100px and change -
            // enormous next to the 44px dials every page uses. The cell height
            // is capped at what a page calls a readable knob and the block is
            // centred in the air that is left, so the card reads as the same
            // instrument as the rest of the panel, just wider.
            const int gap = 6;
            const int rowH = juce::jmin ((r.getHeight() - gap * ((int) rows_.size() - 1))
                                             / (int) rows_.size(),
                                         osui::metrics::kGoodCellH + 4);
            const int blockH = rowH * (int) rows_.size() + gap * ((int) rows_.size() - 1);
            int y = r.getY() + juce::jmax (0, (r.getHeight() - blockH) / 2);
            for (auto& row : rows_)
            {
                const int n = (int) row.cells.size();
                if (n == 0)
                    continue;
                const int w = r.getWidth() / n;
                for (int i = 0; i < n; ++i)
                    row.cells[(size_t) i].comp->setBounds (
                        r.getX() + i * w, y, w, rowH);
                y += rowH + gap;
            }
        }

        void paint (juce::Graphics& g) override
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (full, 6.0f);
            g.setColour (accent_.base.withAlpha (0.35f));
            g.drawRoundedRectangle (full, 6.0f, 1.0f);
        }

    private:
        struct Cell
        {
            juce::Component* comp = nullptr;
            SyncCell* sync = nullptr;
        };
        struct Row
        {
            std::vector<std::string> names;
            std::vector<Cell> cells;
        };

        // Same three-way split the train's columns use: a labelled table entry
        // is a switch when the range is one step, a dropdown when it is more,
        // and a dial otherwise.
        void buildRow (Row& row)
        {
            for (const auto& name : row.names)
            {
                if (! hasEngineControl (proc_, name))
                    continue;
                const auto* d = detailsFor (name);
                if (d == nullptr)
                    continue;

                Cell cell;
                if (isSwitch (*d))
                {
                    auto* c = new SwitchCell (proc_, name, accent_.base);
                    cell.comp = c;
                    cell.sync = c;
                    cells_.add (c);
                }
                else if (isChoice (*d))
                {
                    auto* c = new ChoiceCell (proc_, name, accent_.base);
                    cell.comp = c;
                    cell.sync = c;
                    cells_.add (c);
                }
                else
                {
                    auto* c = new KnobCell (proc_, name, accent_.base, accent_.tip);
                    cell.comp = c;
                    cell.sync = c;
                    cells_.add (c);
                }
                addAndMakeVisible (cell.comp);
                row.cells.push_back (cell);
            }
        }

        static void hint (juce::Component* comp, bool on)
        {
            if (auto* t = dynamic_cast<moddrag::ModDropTarget*> (comp))
                on ? t->beginDragHint() : t->endDragHint();
        }

        static void matrix (juce::Component* comp, const std::function<void()>& fn)
        {
            if (auto* t = dynamic_cast<moddrag::ModDropTarget*> (comp))
                t->setShowInMatrixHandler (fn);
        }

        ErraSynthAudioProcessor& proc_;
        Accent accent_;
        juce::Label title_;
        std::vector<Row> rows_;
        juce::OwnedArray<juce::Component> cells_;
    };

    // ---- the pedal chain strip ----------------------------------------------
    //  Ten pedals laid out by the engine's chain order. One drag state machine
    //  lives here and listens on every pedal; the marker it draws while a
    //  pedal is in flight is the gap the pedal will land in.
    class PedalStrip : public juce::Component
    {
    public:
        PedalStrip (ErraSynthAudioProcessor& p,
                    std::function<void (int)> onSelect)
            : proc_ (p), onSelect_ (std::move (onSelect))
        {
            setInterceptsMouseClicks (false, true);
            for (const auto& spec : fxpedals::pedalSpecs())
            {
                auto ped = std::make_unique<FxPedal> (p, spec);
                ped->addMouseListener (this, false);
                addAndMakeVisible (*ped);
                pedals_.push_back (std::move (ped));
            }
            syncFromEngine();
            refreshSelection();
        }

        int selectedEffect() const { return selected_; }

        void syncFromEngine()
        {
            std::vector<int> chain ((size_t) serum_tables::kNumVitalEffects, 0);
            fxpedals::decodeChainOrder (chain.data(),
                                        engineRawValue (proc_, "effect_chain_order"),
                                        (int) chain.size());
            if (chain != chain_)
            {
                chain_ = chain;
                layoutPedals();
            }
            for (auto& ped : pedals_)
                ped->syncFromEngine();
        }

        void paint (juce::Graphics& g) override
        {
            if (chain_.size() < 2)
                return;

            // The cable runs behind the pedals; the gaps show it. Everything
            // else about the chain order is said by the order itself.
            g.setColour (osui::kBodyText.withAlpha (0.18f));
            auto full = getLocalBounds().toFloat();
            g.fillRect (full.getX() + 2.0f, 10.0f, full.getWidth() - 4.0f, 2.0f);

            if (dragging_ && dragTo_ >= 0)
            {
                const auto* spec = &fxpedals::pedalSpecs()[(size_t) chain_[(size_t) dragFrom_]];
                g.setColour (spec->accent.base);
                const float mx = markerX ((float) dragTo_);
                g.fillRect (mx - 1.0f, 4.0f, 2.0f, getHeight() - 8.0f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            auto* ped = dynamic_cast<FxPedal*> (e.eventComponent);
            if (ped == nullptr)
                return;
            dragFrom_ = positionOf (ped->effectIndex());
            dragTo_ = -1;
            dragging_ = false;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragFrom_ < 0)
                return;
            if (! dragging_ && e.getDistanceFromDragStart() >= 4
                && pedalAt ((size_t) dragFrom_).draggable())
            {
                dragging_ = true;
            }
            if (! dragging_)
                return;
            const int m = markerFor ((float) e.getEventRelativeTo (this).getPosition().x);
            if (m != dragTo_)
            {
                dragTo_ = m;
                repaint();
            }
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            juce::ignoreUnused (e);
            if (dragFrom_ < 0)
                return;

            FxPedal& ped = pedalAt ((size_t) dragFrom_);
            if (dragging_ && dragTo_ >= 0 && dragTo_ != dragFrom_)
            {
                movePedal (dragFrom_, dragTo_);
            }
            else if (! dragging_)
            {
                selected_ = ped.effectIndex();
                refreshSelection();
                if (onSelect_ != nullptr)
                    onSelect_ (selected_);
            }

            dragFrom_ = dragTo_ = -1;
            dragging_ = false;
            repaint();
        }

        void resized() override { layoutPedals(); }

    private:
        FxPedal& pedalAt (int effectIndex)
        {
            for (auto& ped : pedals_)
                if (ped->effectIndex() == effectIndex)
                    return *ped;
            return *pedals_[0];
        }

        int positionOf (int effectIndex) const
        {
            for (size_t i = 0; i < chain_.size(); ++i)
                if (chain_[i] == effectIndex)
                    return (int) i;
            return 0;
        }

        void layoutPedals()
        {
            const int n = (int) chain_.size();
            if (n == 0)
                return;
            const int gap = 5;
            const int pad = 4;
            step_ = (float) (getWidth() - pad * 2 + gap) / (float) n;
            pedalW_ = (int) (step_ - (float) gap);
            x0_ = (float) pad;
            for (int i = 0; i < n; ++i)
            {
                auto& ped = pedalAt (chain_[(size_t) i]);
                ped.setBounds ((int) x0_ + i * (int) step_, 0, pedalW_, getHeight());
            }
        }

        // The marker index m means "the dragged pedal lands before whatever
        // sits at chain position m now" (m == size means after the last).
        int markerFor (float x) const
        {
            const int n = (int) chain_.size();
            int k = (int) std::floor ((x - x0_) / step_ + 0.5f);
            k = juce::jlimit (0, n, k);
            return k;
        }

        float markerX (float m) const
        {
            return x0_ + m * step_ - 2.5f;
        }

        void movePedal (int from, int marker)
        {
            std::vector<int> order = chain_;
            const int moving = order[(size_t) from];
            order.erase (order.begin() + from);
            const int insertAt = marker - (marker > from ? 1 : 0);
            order.insert (order.begin() + insertAt, moving);
            chain_ = order;
            layoutPedals();

            // The engine reorders its own chain from this one number - the
            // same write the import path makes when a Serum rack order comes in.
            proc_.setControlValue ("effect_chain_order",
                                   fxpedals::encodeChainOrder (chain_.data(),
                                                               (int) chain_.size()));
        }

        void refreshSelection()
        {
            for (auto& ped : pedals_)
                ped->setSelected (ped->effectIndex() == selected_);
        }

        ErraSynthAudioProcessor& proc_;
        std::function<void (int)> onSelect_;
        std::vector<std::unique_ptr<FxPedal>> pedals_;
        std::vector<int> chain_;
        int selected_ = fxpedals::chainEffectIndex ("distortion");
        int dragFrom_ = -1;
        int dragTo_ = -1;
        bool dragging_ = false;
        float x0_ = 4.0f;
        float step_ = 100.0f;
        int pedalW_ = 96;
    };

    // ---- the page -----------------------------------------------------------
    class FxPedalsPage : public juce::Component
    {
    public:
        FxPedalsPage (ErraSynthAudioProcessor& p, std::function<void()> jumpToOsc)
            : proc_ (p)
        {
            strip_ = std::make_unique<PedalStrip> (p,
                                                   [this] (int idx) { showCard (idx); });
            addAndMakeVisible (*strip_);
            jumpToOsc_ = std::move (jumpToOsc);

            note_.setText ("FILTER FX is edited on the OSC page - it is the last column "
                           "of the source train there. Its slot in this chain moves with "
                           "the pedals around it.",
                           juce::dontSendNotification);
            note_.setJustificationType (juce::Justification::centred);
            note_.setColour (juce::Label::textColourId, osui::kBodyText);
            note_.setFont (osui::labelFont (12.0f));
            addAndMakeVisible (note_);

            jump_.setButtonText ("OPEN OSC PAGE");
            jump_.onClick = [this]
            {
                if (jumpToOsc_ != nullptr)
                    jumpToOsc_();
            };
            addAndMakeVisible (jump_);
            jump_.setVisible (false);
            note_.setVisible (false);

            for (const auto& spec : fxpedals::pedalSpecs())
            {
                const int idx = fxpedals::chainEffectIndex (spec.vitalName);
                if (spec.layout == nullptr)
                    continue;
                cards_[(size_t) idx] = std::make_unique<EffectCard> (p, spec.title,
                                                                     spec.layout(),
                                                                     spec.accent);
                addChildComponent (*cards_[(size_t) idx]);
            }
            showCard (strip_->selectedEffect());
        }

        void syncFromEngine()
        {
            strip_->syncFromEngine();
            if (visible_ != nullptr)
                visible_->syncFromEngine();
        }

        void setDropHintVisible (bool on)
        {
            for (auto& card : cards_)
                card.second->setDropHintVisible (on);
        }

        void setShowInMatrixHandler (const std::function<void()>& fn)
        {
            for (auto& card : cards_)
                card.second->setShowInMatrixHandler (fn);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (8, 6);
            strip_->setBounds (r.removeFromTop (100));
            r.removeFromTop (8);
            note_.setBounds (r);
            auto jumpArea = r.removeFromBottom (30);
            jump_.setBounds (juce::Rectangle<int> (140, 26).withCentre (jumpArea.getCentre()));
            for (auto& card : cards_)
                card.second->setBounds (r);
        }

        void paint (juce::Graphics& g) override { g.fillAll (osui::kPageBg); }

    private:
        void showCard (int effectIndex)
        {
            visible_ = nullptr;
            const bool isNote = effectIndex == fxpedals::chainEffectIndex ("filter_fx");
            note_.setVisible (isNote);
            jump_.setVisible (isNote);
            for (auto& card : cards_)
            {
                const bool show = card.first == (size_t) effectIndex;
                card.second->setVisible (show);
                if (show)
                {
                    visible_ = card.second.get();
                    visible_->syncFromEngine();
                }
            }
        }

        ErraSynthAudioProcessor& proc_;
        std::unique_ptr<PedalStrip> strip_;
        std::map<size_t, std::unique_ptr<EffectCard>> cards_;
        EffectCard* visible_ = nullptr;
        juce::Label note_;
        juce::TextButton jump_;
        std::function<void()> jumpToOsc_;
    };
}
