#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "ControlCells.h"
#include "ModDrag.h"
#include "ErraSynthTheme.h"
#include "PanelLayouts.h"
#include "Visualisers.h"

// ============================================================================
//  ModuleTrain - the OSC page's seven vertical columns, Serum-style.
//
//  The page is a name strip (one chip per module, carrying the module's enable
//  switch) over seven columns, all visible at once. A column is one fixed row
//  of primary knobs, one chip-selected row of secondary knobs and the module's
//  picture above both; the chips at the bottom choose which group of secondary
//  parameters the row shows.
//
//  This deliberately does not go through ParamPanel: a panel sizes its groups
//  by "biggest knob wins" arithmetic with a 46px floor per cell, and a column
//  167px wide putting six knobs in a row needs 27px cells - legible for a dial
//  with a caption under it, invisible by the panel's rules. The rows here are
//  fixed-n instead: the count is the spec's, the cells share the width, and
//  wrapping only happens when the column is too narrow for its group.
// ============================================================================
namespace osui
{
    namespace train
    {
        // One selectable chip at the bottom of a column, or in the name strip.
        class Chip : public juce::Component
        {
        public:
            Chip (juce::String text, juce::Colour accent, bool toggleable = true)
                : text_ (std::move (text)), accent_ (accent), toggleable_ (toggleable)
            {
                setInterceptsMouseClicks (toggleable_, false);
            }

            void setSelected (bool on)
            {
                if (on == selected_)
                    return;
                selected_ = on;
                repaint();
            }

            std::function<void()> onClick;

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (selected_ ? accent_.withAlpha (0.30f) : osui::kWidgetBg);
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour (accent_.withAlpha (selected_ ? 0.85f : 0.30f));
                g.drawRoundedRectangle (r, 4.0f, 1.0f);
                g.setColour (selected_ ? osui::kHeadingText : osui::kBodyText);
                g.setFont (osui::labelFont (10.0f));
                g.drawText (text_, r, juce::Justification::centred, true);
            }

            void mouseUp (const juce::MouseEvent&) override
            {
                if (onClick)
                    onClick();
            }

        private:
            juce::String text_;
            juce::Colour accent_;
            bool toggleable_;
            bool selected_ = false;
        };
    }

    class ModuleColumn : public juce::Component
    {
    public:
        ModuleColumn (ErraSynthAudioProcessor& proc, const ColumnSpec& spec,
                      std::unique_ptr<EngineView> view)
            : proc_ (proc), spec_ (spec), view_ (std::move (view)),
              accent_ (accentForName (spec_.onParam.empty() && ! spec_.primary.empty()
                                          ? spec_.primary.front()
                                          : spec_.onParam))
        {
            // The enable switch rides in the name-strip chip, not here, but the
            // column still needs to know whether its module is in the sound -
            // an out-of-module cell reads at the same reduced alpha a panel uses.
            if (! spec_.onParam.empty() && hasEngineControl (proc_, spec_.onParam))
                onSwitch_ = std::make_unique<ControlSwitch> (proc_, spec_.onParam, accent_.base);

            buildRow (spec_.primary, primary_);

            for (auto& group : spec_.secondary)
            {
                secondary_.emplace_back (group.first, Row());
                buildRow (group.second, secondary_.back().second);
            }

            if (view_ != nullptr)
                addAndMakeVisible (*view_);

            selectedGroup_ = firstNonEmptyGroup();
            refreshChips();
        }

        void syncFromEngine()
        {
            if (view_ != nullptr)
                view_->syncFromEngine();

            if (onSwitch_ != nullptr)
                onSwitch_->syncFromEngine();

            for (auto& c : primary_.cells)
                c.sync->syncFromEngine();
            for (auto& group : secondary_)
                for (auto& c : group.second.cells)
                    c.sync->syncFromEngine();

            const bool on = onSwitch_ == nullptr || onSwitch_->getToggleState();
            if (on != moduleOn_)
            {
                moduleOn_ = on;
                applyAlpha();
                repaint();
            }

            publishDests();
        }

        void setDropHintVisible (bool on)
        {
            for (auto& c : primary_.cells)
                hint (c.comp, on);
            for (auto& group : secondary_)
                if (group.first == selectedGroup_)
                    for (auto& c : group.second.cells)
                        hint (c.comp, on);
        }

        void setShowInMatrixHandler (std::function<void()> fn)
        {
            for (auto& c : primary_.cells)
                matrix (c.comp, fn);
            for (auto& group : secondary_)
                for (auto& c : group.second.cells)
                    matrix (c.comp, fn);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (2, 1);

            // Chips live at the bottom and the rows stack up from them; the
            // picture takes what is left, which is how the dock's curve works.
            auto chips = r.removeFromBottom (kTrainChipH);
            layoutChips (chips);

            auto& group = currentGroup();
            const int secondaryRows = rowsNeeded (group, r.getWidth());
            auto secondary = r.removeFromBottom (secondaryRows * kTrainSecondaryH);
            if (secondaryRows > 0)
                r.removeFromBottom (kTrainGap);

            auto primary = r.removeFromBottom (kTrainPrimaryH);
            if (! primary_.cells.empty())
                r.removeFromBottom (kTrainGap);

            if (view_ != nullptr)
            {
                // Shorter than this and the picture is a sliver; hide it and
                // spend the room on the rows instead.
                view_->setVisible (r.getHeight() >= 60);
                if (r.getHeight() >= 60)
                    view_->setBounds (r);
            }
            else
            {
                chainArt_ = r;
            }

            layoutRow (primary_, primary, kTrainPrimaryH);
            if (secondaryRows > 0)
                layoutRow (group, secondary, kTrainSecondaryH);
        }

        void paint (juce::Graphics& g) override
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (full, 5.0f);
            g.setColour (accent_.base.withAlpha (moduleOn_ ? 0.35f : 0.12f));
            g.drawRoundedRectangle (full, 5.0f, 1.0f);

            // No engine view to draw (FILTER FX): a small schematic of what the
            // module is - two filters chained through it - so the column does
            // not read as a hole in the train.
            if (view_ == nullptr && chainArt_.getHeight() > 24)
            {
                auto art = chainArt_.toFloat().reduced (10.0f, (float) (chainArt_.getHeight() / 3));
                const float h = 14.0f;
                auto a = art.withWidth (art.getWidth() * 0.40f).withHeight (h);
                auto b = art.withRight (art.getRight()).withWidth (art.getWidth() * 0.40f)
                            .withHeight (h).withX (art.getCentreX() - art.getWidth() * 0.20f);
                g.setColour (accent_.base.withAlpha (0.20f));
                g.fillRoundedRectangle (a, 3.0f);
                g.fillRoundedRectangle (b, 3.0f);
                g.setColour (accent_.base.withAlpha (0.45f));
                g.drawText ("FILTER 1 + 2", a, juce::Justification::centred, true);
                g.drawText ("CHAINED", b, juce::Justification::centred, true);
                g.drawLine ({ a.getRight() + 2.0f, art.getCentreY(),
                              b.getX() - 2.0f, art.getCentreY() }, 1.0f);
            }
        }

        // Re-reads what the train's cells publish for the drag tests: a reader
        // aims at rectangles the app wrote, never at ones it re-derived.
        void publishDests()
        {
            if (dumpedDests_ || ! moddrag::traceEnabled() || ! isShowing())
                return;
            dumpedDests_ = true;
            auto dump = [&] (const Row& row)
            {
                for (auto& c : row.cells)
                    if (auto* target = dynamic_cast<moddrag::ModDropTarget*> (c.comp))
                        if (target->acceptsDrop())
                            moddrag::trace ("dest        " + juce::String (target->destination())
                                            + "  screen " + c.comp->getScreenBounds().toString());
            };
            dump (primary_);
            for (auto& group : secondary_)
                if (group.first == selectedGroup_)
                    dump (group.second);
        }

        // The selection changed, so what is on screen changed with it.
        void invalidateDests() { dumpedDests_ = false; }

        const juce::String& title() const { return spec_.title; }
        ControlSwitch* onSwitch() { return onSwitch_.get(); }

    private:
        struct Cell
        {
            juce::Component* comp = nullptr;
            SyncCell* sync = nullptr;
        };
        struct Row
        {
            std::vector<Cell> cells;
        };

        void buildRow (const std::vector<std::string>& names, Row& row)
        {
            for (const auto& name : names)
            {
                if (name == spec_.onParam || ! hasEngineControl (proc_, name))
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

        // Which secondary group opens on: the first that will own at least one
        // control. Every group of every column here has something, but a build
        // that grows out of the engine's table would otherwise open on a chip
        // that shows an empty row.
        juce::String firstNonEmptyGroup() const
        {
            for (const auto& group : secondary_)
                if (! group.second.cells.empty())
                    return group.first;
            return juce::String();
        }

        void refreshChips()
        {
            chips_.clear();
            for (auto& group : secondary_)
            {
                auto* chip = new train::Chip (group.first, accent_.base);
                chip->onClick = [this, chip, &group]
                {
                    selectedGroup_ = group.first;
                    for (auto* c : chips_)
                        static_cast<train::Chip*> (c)->setSelected (false);
                    chip->setSelected (true);
                    invalidateDests();
                    resized();
                };
                addAndMakeVisible (chip);
                chips_.add (chip);
            }
            for (auto* c : chips_)
                static_cast<train::Chip*> (c)
                    ->setSelected (chips_.indexOf (c) == selectedIndex());
            resized();
        }

        int selectedIndex() const
        {
            for (size_t i = 0; i < secondary_.size(); ++i)
                if (secondary_[i].first == selectedGroup_)
                    return (int) i;
            return 0;
        }

        Row& currentGroup()
        {
            static Row empty;
            if (secondary_.empty())
                return empty;
            return secondary_[(size_t) selectedIndex()].second;
        }

        // How many grid rows this group needs at the column's width. The rows
        // are fixed-n, so the count comes from the width: one cell per ~26px,
        // at least one, at most one row per cell.
        int rowsNeeded (const Row& row, int width) const
        {
            const int n = (int) row.cells.size();
            if (n <= 0)
                return 0;
            const int cols = juce::jlimit (1, n, juce::jmax (1, width / 26));
            return (n + cols - 1) / cols;
        }

        void layoutRow (const Row& row, juce::Rectangle<int> area, int cellH)
        {
            const int n = (int) row.cells.size();
            if (n <= 0 || area.getWidth() <= 0)
                return;
            const int cols = juce::jlimit (1, n, juce::jmax (1, area.getWidth() / 26));
            const int w = area.getWidth() / cols;
            const int h = juce::jmin (cellH, juce::jmax (1, area.getHeight()
                                    / juce::jmax (1, (n + cols - 1) / cols)));
            for (int i = 0; i < n; ++i)
                row.cells[(size_t) i].comp->setBounds (
                    area.getX() + (i % cols) * w, area.getY() + (i / cols) * h, w, h);
        }

        void layoutChips (juce::Rectangle<int> area)
        {
            const int n = chips_.size();
            if (n <= 0)
                return;
            const int w = area.getWidth() / n;
            for (int i = 0; i < n; ++i)
                chips_[i]->setBounds (area.getX() + i * w + 1, area.getY(),
                                      w - 2, area.getHeight());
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

        void applyAlpha()
        {
            const float a = moduleOn_ ? 1.0f : 0.42f;
            for (auto& c : primary_.cells)
                c.comp->setAlpha (a);
            for (auto& group : secondary_)
                for (auto& c : group.second.cells)
                    c.comp->setAlpha (a);
        }

        ErraSynthAudioProcessor& proc_;
        ColumnSpec spec_;
        std::unique_ptr<EngineView> view_;
        Accent accent_;
        std::unique_ptr<ControlSwitch> onSwitch_;

        juce::OwnedArray<juce::Component> cells_;
        juce::OwnedArray<juce::Component> chips_;
        Row primary_;
        std::vector<std::pair<juce::String, Row>> secondary_;
        juce::String selectedGroup_;
        juce::Rectangle<int> chainArt_;
        bool moduleOn_ = true;
        bool dumpedDests_ = false;

        static constexpr int kTrainGap = 3;
        static constexpr int kTrainPrimaryH = 46;   // dial 35 + caption 11
        static constexpr int kTrainSecondaryH = 38; // dial 27 + caption 11
        static constexpr int kTrainChipH = 24;
    };

    // The OSC page: a name strip of module chips over the seven columns. Same
    // surface as ModulePage so the editor can hold both behind one tab strip.
    class ModuleTrainPage : public juce::Component
    {
    public:
        explicit ModuleTrainPage (ErraSynthAudioProcessor& proc) : proc_ (proc)
        {
            auto specs = sourceColumns();
            widths_ = sourceColumnWidths();

            auto viewsOff = viewsDisabled();
            for (size_t i = 0; i < specs.size(); ++i)
            {
                auto& spec = specs[i];
                std::unique_ptr<EngineView> view;
                if (! viewsOff)
                    view = makeView (spec);
                columns_.push_back (std::make_unique<ModuleColumn> (proc_, spec,
                                                                    std::move (view)));
                addAndMakeVisible (*columns_.back());
            }

            buildNameStrip();
        }

        void syncFromEngine()
        {
            for (auto& c : columns_)
                c->syncFromEngine();
        }

        void setDropHintVisible (bool on)
        {
            for (auto& c : columns_)
                c->setDropHintVisible (on);
        }

        void setShowInMatrixHandler (std::function<void()> fn)
        {
            for (auto& c : columns_)
                c->setShowInMatrixHandler (fn);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (3, 0);

            auto strip = r.removeFromTop (kTrainNameH);
            r.removeFromTop (kTrainGap);
            r.reduce (0, 2);
            layoutStrip (strip);

            // The sketch's widths, with any leftover pixel spread over the
            // widest columns rather than left as a ragged gap on the right.
            const int n = (int) columns_.size();
            const int gapTotal = (n - 1) * kTrainGap;
            int widthsTotal = 0;
            for (int w : widths_)
                widthsTotal += w;
            const int slack = juce::jmax (0, r.getWidth() - gapTotal - widthsTotal);
            int x = r.getX();
            for (int i = 0; i < n; ++i)
            {
                const int w = widths_[(size_t) i] + (i < 3 ? slack / 3 : 0);
                columns_[(size_t) i]->setBounds (x, r.getY(), w, r.getHeight());
                x += w + kTrainGap;
            }
        }

    private:
        std::unique_ptr<EngineView> makeView (const ColumnSpec& spec)
        {
            if (spec.title.startsWith ("OSC"))
                return std::make_unique<WaveView> (proc_, spec.title.fromFirstOccurrenceOf ("OSC ", false, false).getIntValue());
            if (spec.title == "SAMPLE")
                return std::make_unique<SampleView> (proc_);
            if (spec.title.startsWith ("FILTER ")
                && ! spec.title.contains ("FX"))
                return std::make_unique<FilterResponseView> (proc_,
                                                             spec.title.endsWith ("2") ? 2 : 1);
            return nullptr;     // FILTER FX: the column draws the chain art
        }

        void buildNameStrip()
        {
            for (auto& c : columns_)
            {
                auto* chip = new train::Chip (c->title(), c->title().startsWith ("FILTER")
                                                            ? kAccentFilter.base
                                                            : kAccentOsc.base, false);
                stripChips_.add (chip);
                addAndMakeVisible (chip);
            }
            // The enable switches sit on top of their chips, right-aligned, the
            // way a panel's header used to carry them.
            for (auto& c : columns_)
                if (auto* s = c->onSwitch())
                    addAndMakeVisible (s);
        }

        void layoutStrip (juce::Rectangle<int> area)
        {
            const int n = (int) columns_.size();
            // Same widths the columns get below, computed from the same numbers
            // rather than from getBoundsInParent: resized() lays the strip out
            // before it lays the columns down, and a strip measured off last
            // frame's bounds would draw nothing at all on the first pass.
            int x = area.getX();
            for (int i = 0; i < n; ++i)
            {
                const int w = widths_[(size_t) i] + (i < 3 ? slackPerWide() : 0);
                stripChips_[i]->setBounds (x, area.getY() + 1, w - 2, area.getHeight() - 2);
                if (auto* s = columns_[(size_t) i]->onSwitch())
                {
                    const int d = juce::jmin (15, area.getHeight() - 6);
                    s->setBounds (juce::Rectangle<int> (d, d).withCentre (
                        { x + w - 4 - d / 2 - 2, area.getCentreY() }));
                }
                x += w + kTrainGap;
            }
        }

        // The slack the column row hands the three oscillator columns; the strip
        // has to agree with it or the switches drift off their chips.
        int slackPerWide() const
        {
            int widthsTotal = 0;
            for (int w : widths_)
                widthsTotal += w;
            const int gapTotal = ((int) columns_.size() - 1) * kTrainGap;
            auto r = getLocalBounds().reduced (3, 0);
            const int slack = juce::jmax (0, r.getWidth() - gapTotal - widthsTotal);
            return slack / 3;
        }

        ErraSynthAudioProcessor& proc_;
        std::vector<std::unique_ptr<ModuleColumn>> columns_;
        juce::OwnedArray<juce::Component> stripChips_;
        std::vector<int> widths_;

        static constexpr int kTrainGap = 4;
        static constexpr int kTrainNameH = 26;
    };
}
