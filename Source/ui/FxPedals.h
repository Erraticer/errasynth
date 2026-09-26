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
//  One train of ten pedals in the engine's real chain order. Every pedal
//  carries its own controls: a 2x2 face of the effect's primary knobs while
//  it is unselected, and - when clicked - the pedal widens to take the room
//  the others give up and lays every parameter of the effect out in a grid
//  of up to four rows. Nothing is hidden behind a second panel any more:
//  what a pedal does is written on the pedal.
//
//  Dragging a pedal onto another slot really reorders the signal chain: the
//  engine already holds the chain order as the single parameter
//  "effect_chain_order" (a Lehmer code over the ten effects, see
//  serum_tables and vital's ReorderableEffectChain), so a drag just writes a
//  new code through setControlValue() like any other control. FILTER FX is
//  edited on the OSC page, so its pedal is a signpost - narrow, not
//  draggable - and selecting it offers the jump instead of knobs.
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
        std::vector<const char*> face;  // the 2x2 shown on an unselected pedal
    };

    inline const std::vector<PedalSpec>& pedalSpecs()
    {
        static const std::vector<PedalSpec> specs = {
            { "DIST",  "distortion",        "distortion_",        kAccentDistort, distortionLayout,        false,
              { "distortion_drive", "distortion_mix", "distortion_filter_cutoff", "distortion_filter_resonance" } },
            { "CHOR",  "chorus",            "chorus_",            kAccentFx,      chorusLayout,            false,
              { "chorus_frequency", "chorus_feedback", "chorus_voices", "chorus_dry_wet" } },
            { "FLAN",  "flanger",           "flanger_",           kAccentFx,      flangerLayout,           false,
              { "flanger_frequency", "flanger_feedback", "flanger_mod_depth", "flanger_dry_wet" } },
            { "PHAS",  "phaser",            "phaser_",            kAccentFx,      phaserLayout,            false,
              { "phaser_frequency", "phaser_feedback", "phaser_mod_depth", "phaser_dry_wet" } },
            { "COMP",  "compressor",        "compressor_",        kAccentComp,    compressorLayout,        false,
              { "compressor_attack", "compressor_release", "compressor_mix", "compressor_enabled_bands" } },
            { "EQ",    "eq",                "eq_",                kAccentEq,      equalizerLayout,         false,
              { "eq_low_gain", "eq_band_gain", "eq_high_gain", "eq_band_cutoff" } },
            { "DELAY", "delay",             "delay_",             kAccentDelay,   delayLayout,             false,
              { "delay_frequency", "delay_feedback", "delay_dry_wet", "delay_filter_cutoff" } },
            { "REV",   "reverb",            "reverb_",            kAccentReverb,  reverbLayout,            false,
              { "reverb_decay_time", "reverb_size", "reverb_stereo_width", "reverb_dry_wet" } },
            { "SHIFT", "frequency_shifter", "frequency_shifter_", kAccentFx,      frequencyShifterLayout,  false,
              { "frequency_shifter_shift", "frequency_shifter_feedback", "frequency_shifter_width", "frequency_shifter_dry_wet" } },
            { "F.FX",  "filter_fx",         "filter_fx_",         kAccentFx,      nullptr,                 true,
              {} },
        };
        return specs;
    }

    // Everything this page can reach - for the editor's claim ledger, so the
    // catch-all page does not offer a second copy of any of it. The face
    // names are all drawn from the layouts, so listing them again here is
    // not needed.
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
    //  The face cells (the unselected 2x2) and the full grid (every parameter
    //  the effect owns) are both built once and kept; selection only toggles
    //  which set is visible, so flipping between pedals never rebuilds
    //  anything. No mouse handling of its own: the strip listens on every
    //  pedal and decides between a click (select) and a drag (reorder) from
    //  the gesture, which keeps the state machine in one place. The LED keeps
    //  its own click.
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

            if (spec.layout != nullptr)
            {
                for (const char* name : spec.face)
                    buildCell (name, faceCells_);
                for (const auto& group : spec.layout())
                    for (const auto& name : group.params)
                        buildCell (name, fullCells_);
            }

            setTooltip (juce::String (spec.title)
                        + (spec.onOscPage ? juce::String (" - edited on the OSC page")
                                          : juce::String (" - click to expand, drag to reorder")));
        }

        int effectIndex() const { return fxpedals::chainEffectIndex (spec_.vitalName); }
        bool draggable() const { return ! spec_.onOscPage; }
        const char* title() const { return spec_.title; }

        // For the strip's test trace: where the LED sits on screen, asked of
        // the LED itself rather than re-derived, or (-1, -1) on a pedal that
        // has none (the FILTER FX signpost).
        juce::Point<int> ledScreenPoint() const
        {
            return led_ != nullptr ? led_->getScreenBounds().getCentre()
                                   : juce::Point<int> (-1, -1);
        }

        void setSelected (bool s)
        {
            if (s == selected_)
                return;
            selected_ = s;
            updateVisibility();
            if (s)
                for (auto& cell : fullCells_)
                    cell.sync->syncFromEngine();
            repaint();
        }

        void syncFromEngine()
        {
            if (led_ != nullptr)
                led_->syncFromEngine();
            const bool on = led_ == nullptr || led_->isOn();
            if (on != on_)
            {
                on_ = on;
                setAlpha (on_ ? 1.0f : 0.55f);
                repaint();
            }
            for (auto& cell : faceCells_)
                cell.sync->syncFromEngine();
            if (selected_)
                for (auto& cell : fullCells_)
                    cell.sync->syncFromEngine();
        }

        void setDropHintVisible (bool on)
        {
            for (auto* cells : { &faceCells_, &fullCells_ })
                for (auto& cell : *cells)
                    hint (cell.comp, on);
        }

        void setShowInMatrixHandler (const std::function<void()>& fn)
        {
            for (auto* cells : { &faceCells_, &fullCells_ })
                for (auto& cell : *cells)
                    matrix (cell.comp, fn);
        }

        void paint (juce::Graphics& g) override
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (full, 6.0f);
            g.setColour (spec_.accent.base.withAlpha (selected_ ? 0.95f : 0.35f));
            g.drawRoundedRectangle (full, 6.0f, selected_ ? 1.5f : 1.0f);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            if (led_ != nullptr)
                led_->setBounds (juce::Rectangle<int> (12, 12).withX (r.getCentreX() - 6).withY (5));
            name_.setBounds (r.removeFromBottom (24).reduced (3, 2));
            auto body = r.withTrimmedTop (18);

            if (spec_.onOscPage || spec_.layout == nullptr)
                return;
            if (selected_)
                layoutGrid (fullCells_, body, kFullColumns, osui::metrics::kGoodCellH);
            else
                layoutGrid (faceCells_, body, 2, 46);
        }

    private:
        struct Cell
        {
            juce::Component* comp = nullptr;
            SyncCell* sync = nullptr;
        };

        static constexpr int kFullColumns = 4;

        void buildCell (const std::string& name, std::vector<Cell>& into)
        {
            if (! hasEngineControl (proc_, name))
                return;
            const auto* d = detailsFor (name);
            if (d == nullptr)
                return;

            Cell cell;
            if (isSwitch (*d))
            {
                auto* c = new SwitchCell (proc_, name, spec_.accent.base);
                cell.comp = c;
                cell.sync = c;
                cells_.add (c);
            }
            else if (isChoice (*d))
            {
                auto* c = new ChoiceCell (proc_, name, spec_.accent.base);
                cell.comp = c;
                cell.sync = c;
                cells_.add (c);
            }
            else
            {
                auto* c = new KnobCell (proc_, name, spec_.accent.base, spec_.accent.tip);
                cell.comp = c;
                cell.sync = c;
                cells_.add (c);
            }
            addAndMakeVisible (cell.comp);
            into.push_back (cell);
        }

        // A centred grid: the face reads as a little rack module rather than a
        // panel squeezed into a pedal, and a selected pedal with fewer rows
        // than the tallest one keeps its knobs at the same height as theirs.
        void layoutGrid (std::vector<Cell>& cells, juce::Rectangle<int> area,
                         int cols, int rowH)
        {
            const int n = (int) cells.size();
            if (n == 0)
                return;
            const int gap = 4;
            const int rows = (n + cols - 1) / cols;
            rowH = juce::jmin (rowH, (area.getHeight() - gap * (rows - 1)) / rows);
            const int blockH = rowH * rows + gap * (rows - 1);
            const int cw = (area.getWidth() - gap * (cols - 1)) / cols;
            int y = area.getY() + juce::jmax (0, (area.getHeight() - blockH) / 2);
            for (int i = 0; i < n; ++i)
            {
                const int row = i / cols;
                const int col = i % cols;
                cells[(size_t) i].comp->setBounds (
                    area.getX() + col * (cw + gap), y + row * (rowH + gap), cw, rowH);
            }
        }

        void updateVisibility()
        {
            for (auto& cell : faceCells_)
                cell.comp->setVisible (! selected_);
            for (auto& cell : fullCells_)
                cell.comp->setVisible (selected_);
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
        const fxpedals::PedalSpec& spec_;
        std::unique_ptr<FxLed> led_;
        juce::Label name_;
        std::vector<Cell> faceCells_;
        std::vector<Cell> fullCells_;
        juce::OwnedArray<juce::Component> cells_;
        bool selected_ = false;
        bool on_ = true;
    };

    // ---- the pedal chain strip ----------------------------------------------
    //  Ten pedals laid out by the engine's chain order. Unselected pedals are
    //  one fixed width and the selected one takes the room that is left, so
    //  widening a pedal is literally the other pedals making space. One drag
    //  state machine lives here and listens on every pedal; the marker it
    //  draws while a pedal is in flight is the gap the pedal will land in.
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

        void setDropHintVisible (bool on)
        {
            for (auto& ped : pedals_)
                ped->setDropHintVisible (on);
        }

        void setShowInMatrixHandler (const std::function<void()>& fn)
        {
            for (auto& ped : pedals_)
                ped->setShowInMatrixHandler (fn);
        }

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
            publishSlots();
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

        // Widths: the signpost (FILTER FX) is narrow, unselected pedals carry
        // a 2x2 face and the selected one takes whatever room is left. With
        // the editor at its designed size that left-over is four 50px columns,
        // which is what the tallest effect (the compressor, 16 parameters
        // over four rows) needs; smaller windows just squeeze the grid.
        void layoutPedals()
        {
            dumpedSlots_ = false;   // whatever was published no longer holds
            const int n = (int) chain_.size();
            if (n == 0)
                return;
            const int gap = 5;
            const int pad = 4;
            int taken = pad * 2 + gap * (n - 1);
            for (int idx : chain_)
                taken += pedalAt (idx).draggable() ? kPedalW : kSignpostW;
            const int selectedW = juce::jmax (kMinSelectedW,
                                              getWidth() - taken);

            int x = pad;
            slots_.clear();
            for (int i = 0; i < n; ++i)
            {
                auto& ped = pedalAt (chain_[(size_t) i]);
                const int w = chain_[(size_t) i] == selected_ ? selectedW
                            : (ped.draggable() ? kPedalW : kSignpostW);
                ped.setBounds (x, 0, w, getHeight());
                slots_.push_back ({ (float) x, (float) w });
                x += w + gap;
            }
        }

        // Publishes the slot rectangles for the drag tests: a reader aims at
        // rectangles the app wrote, never at ones it re-derived. One dump per
        // layout; any relayout republishes on the next sync.
        void publishSlots()
        {
            if (dumpedSlots_ || chain_.empty()
                || ! moddrag::traceEnabled() || ! isShowing())
                return;
            dumpedSlots_ = true;
            moddrag::trace ("strip       screen " + getScreenBounds().toString());
            for (int i = 0; i < (int) chain_.size(); ++i)
            {
                const int idx = chain_[(size_t) i];
                FxPedal& ped = pedalAt (idx);
                juce::String line ("pedal slot  " + juce::String (i)
                                   + " " + juce::String (idx)
                                   + " " + ped.title()
                                   + "  screen " + ped.getScreenBounds().toString());
                const auto led = ped.ledScreenPoint();
                if (led.x >= 0)
                    line << "  led " << led.x << " " << led.y;
                if (idx == selected_)
                    line << "  SELECTED";
                moddrag::trace (line);
            }
        }

        // The marker index m means "the dragged pedal lands before whatever
        // sits at chain position m now" (m == size means after the last).
        int markerFor (float x) const
        {
            const int n = (int) chain_.size();
            for (int i = 0; i < n; ++i)
                if (x < slots_[(size_t) i].x + slots_[(size_t) i].w * 0.5f)
                    return i;
            return n;
        }

        float markerX (float m) const
        {
            if (m >= (int) chain_.size())
                return slots_.back().x + slots_.back().w + 2.5f;
            return slots_[(size_t) m].x - 2.5f;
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
            layoutPedals();
        }

        struct Slot { float x; float w; };

        static constexpr int kPedalW      = 80;   // an unselected 2x2 face
        static constexpr int kSignpostW   = 56;   // FILTER FX
        static constexpr int kMinSelectedW = 170;

        ErraSynthAudioProcessor& proc_;
        std::function<void (int)> onSelect_;
        std::vector<std::unique_ptr<FxPedal>> pedals_;
        std::vector<int> chain_;
        std::vector<Slot> slots_;
        bool dumpedSlots_ = false;
        int selected_ = fxpedals::chainEffectIndex ("distortion");
        int dragFrom_ = -1;
        int dragTo_ = -1;
        bool dragging_ = false;
    };

    // ---- the page -----------------------------------------------------------
    class FxPedalsPage : public juce::Component
    {
    public:
        FxPedalsPage (ErraSynthAudioProcessor& p, std::function<void()> jumpToOsc)
        {
            strip_ = std::make_unique<PedalStrip> (p,
                                                   [this] (int idx) { showSignpost (idx); });
            addAndMakeVisible (*strip_);
            jumpToOsc_ = std::move (jumpToOsc);

            note_.setText ("FILTER FX is edited on the OSC page - it is the last column "
                           "of the source train there. Its slot in this chain moves with "
                           "the pedals around it.",
                           juce::dontSendNotification);
            note_.setJustificationType (juce::Justification::centredLeft);
            note_.setColour (juce::Label::textColourId, osui::kBodyText);
            note_.setFont (osui::labelFont (11.0f));
            note_.setMinimumHorizontalScale (0.6f);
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
        }

        void syncFromEngine()
        {
            strip_->syncFromEngine();
        }

        void setDropHintVisible (bool on)
        {
            strip_->setDropHintVisible (on);
        }

        void setShowInMatrixHandler (const std::function<void()>& fn)
        {
            strip_->setShowInMatrixHandler (fn);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (8, 6);
            auto bottom = r.removeFromBottom (32);
            strip_->setBounds (r);

            jump_.setBounds (juce::Rectangle<int> (140, 26)
                                 .withRightX (bottom.getRight())
                                 .withY (bottom.getCentreY() - 13));
            note_.setBounds (bottom.removeFromLeft (jump_.getX() - 8 - bottom.getX()));
        }

        void paint (juce::Graphics& g) override { g.fillAll (osui::kPageBg); }

    private:
        void showSignpost (int effectIndex)
        {
            const bool isNote = effectIndex == fxpedals::chainEffectIndex ("filter_fx");
            note_.setVisible (isNote);
            jump_.setVisible (isNote);
        }

        std::unique_ptr<PedalStrip> strip_;
        juce::Label note_;
        juce::TextButton jump_;
        std::function<void()> jumpToOsc_;
    };
}
