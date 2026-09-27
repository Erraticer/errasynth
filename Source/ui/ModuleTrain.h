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
        class Chip : public juce::Component,
                     public juce::SettableTooltipClient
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

            // How many unison voices the module behind this chip is stacking.
            // Zero means "not a unison chip" and draws nothing extra. Vital
            // draws the stack as a fan of overlapping waveforms under the
            // unison chip; at 18px there is no room for that, so the count is
            // shown as a small ladder of bars - the same read at a glance, in
            // the space the chip actually has.
            void setStack (int voices)
            {
                if (voices == stack_)
                    return;
                stack_ = voices;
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

                auto textArea = r;
                if (stack_ > 1)
                {
                    // Up to five bars, one per voice, tallest in the middle so
                    // the shape reads as a fan rather than as a bar chart. The
                    // label shifts right by exactly the room they take.
                    constexpr float barW = 1.6f;
                    constexpr float barGap = 1.2f;
                    const int bars = juce::jmin (5, stack_);
                    const float blockW = (float) bars * barW + (float) (bars - 1) * barGap;
                    auto barsArea = textArea.removeFromLeft (2.0f + blockW + 3.0f);
                    barsArea = barsArea.withSizeKeepingCentre (blockW, barsArea.getHeight() - 6.0f);

                    const float maxH = barsArea.getHeight();
                    for (int i = 0; i < bars; ++i)
                    {
                        const float t = bars == 1 ? 1.0f
                                                  : 1.0f - std::abs ((float) i - (bars - 1) * 0.5f)
                                                            / ((bars - 1) * 0.5f);
                        const float h = maxH * (0.35f + 0.65f * t);
                        const float x = barsArea.getX() + (float) i * (barW + barGap);
                        g.setColour (osui::kHeadingText.withAlpha (0.45f + 0.5f * t));
                        g.fillRect (juce::Rectangle<float> (x, barsArea.getCentreY() - h * 0.5f,
                                                            barW, h));
                    }
                }

                g.setColour (selected_ ? osui::kHeadingText : osui::kBodyText);
                g.setFont (osui::labelFont (10.0f));
                g.drawText (text_, textArea, juce::Justification::centred, true);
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
            int stack_ = 0;
        };

        // The tab strip of a merged column (FILTER 1 | FILTER 2). Each tab is
        // half the strip: its label selects what the column edits, and the dot
        // on the right switches that module in and out - the two jobs the
        // name-strip switch does for every other column, both of which this
        // column has to do twice.
        class PairTabs : public juce::Component
        {
        public:
            PairTabs (juce::Colour accent, juce::StringArray labels) : accent_ (accent)
            {
                setInterceptsMouseClicks (true, false);
                tabs_ = std::move (labels);
                on_.resize ((size_t) tabs_.size(), true);
            }

            // A tab body was clicked: hand over the index to edit.
            std::function<void (int)> onSelect;
            // A dot was clicked: flip that module's enable switch.
            std::function<void (int)> onToggle;

            void setActive (int index)
            {
                if (index == active_)
                    return;
                active_ = index;
                repaint();
            }

            void setOn (int index, bool on)
            {
                if (index < 0 || index >= (int) on_.size() || on_[(size_t) index] == on)
                    return;
                on_[(size_t) index] = on;
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds();
                const int n = juce::jmax (1, (int) tabs_.size());
                const int w = r.getWidth() / n;
                for (int i = 0; i < (int) tabs_.size(); ++i)
                {
                    auto cell = juce::Rectangle<int> (r.getX() + i * w, r.getY(), w, r.getHeight());
                    const bool active = i == active_;
                    const bool on = on_[(size_t) i];
                    auto body = cell.toFloat().reduced (1.0f, 0.0f);

                    g.setColour (active ? accent_.withAlpha (on ? 0.30f : 0.10f) : osui::kWidgetBg);
                    g.fillRoundedRectangle (body, 4.0f);
                    g.setColour (accent_.withAlpha (active ? 0.85f : 0.30f));
                    g.drawRoundedRectangle (body, 4.0f, 1.0f);

                    // The dot is the module's power: filled when the module is
                    // in the sound, a hollow circle when it is switched out.
                    auto dot = juce::Rectangle<float> (7.0f, 7.0f)
                                   .withCentre ({ cell.getRight() - 11.0f,
                                                  (float) cell.getCentreY() });
                    if (on)
                    {
                        g.setColour (accent_.withAlpha (active ? 1.0f : 0.6f));
                        g.fillEllipse (dot);
                    }
                    else
                    {
                        g.setColour (osui::kBodyText.withAlpha (0.45f));
                        g.drawEllipse (dot, 1.0f);
                    }

                    g.setColour (active ? osui::kHeadingText : osui::kBodyText);
                    g.setFont (osui::labelFont (11.0f));
                    g.drawText (tabs_[i], cell.withTrimmedRight (16), juce::Justification::centred, true);

                    if (active)
                    {
                        g.setColour (accent_);
                        g.fillRect ((float) cell.getX() + 3.0f,
                                    (float) cell.getBottom() - 2.0f,
                                    (float) cell.getWidth() - 6.0f, 2.0f);
                    }
                }
            }

            void mouseUp (const juce::MouseEvent& e) override
            {
                const int i = hit (e);
                if (i < 0)
                    return;
                // The dot sits in the last ~18px of the tab: that square is the
                // switch, the rest of the tab selects.
                const int dotLeft = tabRect (i).getRight() - 18;
                if (e.x >= dotLeft)
                {
                    if (onToggle)
                        onToggle (i);
                }
                else if (onSelect)
                {
                    onSelect (i);
                }
            }

        private:
            juce::Rectangle<int> tabRect (int i) const
            {
                const int n = juce::jmax (1, (int) tabs_.size());
                const int w = getWidth() / n;
                return { i * w, 0, w, getHeight() };
            }

            int hit (const juce::MouseEvent& e) const
            {
                for (int i = 0; i < (int) tabs_.size(); ++i)
                    if (tabRect (i).contains (e.getPosition()))
                        return i;
                return -1;
            }

            juce::Colour accent_;
            juce::StringArray tabs_;
            std::vector<bool> on_;
            int active_ = 0;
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
            paired_ = ! spec_.tabs.empty();

            if (paired_)
            {
                // A merged column is one set of rows whose parameter names carry
                // the active tab's prefix. Switching tabs rebuilds the rows
                // against the other prefix - the engine poll refreshes them
                // immediately, so there is no stale frame to see - and that
                // keeps one code path for the rows, the input chips and the
                // distortion caption instead of two that must agree.
                tabs_ = std::make_unique<train::PairTabs> (
                    accent_.base, tabLabels (spec_));
                tabs_->onSelect = [this] (int i) { selectTab (i); };
                tabs_->onToggle = [this] (int i) { toggleTab (i); };
                addAndMakeVisible (*tabs_);
            }
            else if (! spec_.onParam.empty() && hasEngineControl (proc_, spec_.onParam))
            {
                onSwitch_ = std::make_unique<ControlSwitch> (proc_, spec_.onParam, accent_.base);
            }

            buildRows();
            buildInputChips();
            wireDistortionCaption();

            if (view_ != nullptr)
                addAndMakeVisible (*view_);

            selectedGroup_ = firstNonEmptyGroup();
            refreshChips();
            syncTabState();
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
                for (auto& c : group.row.cells)
                    c.sync->syncFromEngine();

            const bool on = activeOn();
            if (on != moduleOn_)
            {
                moduleOn_ = on;
                applyAlpha();
                repaint();
            }
            syncTabState();

            // The jump button's count is engine state: refresh it on the same
            // poll that refreshes everything else, and only repaint on change.
            if (summary_ != nullptr)
            {
                const int count = summary_();
                if (count != summaryValue_)
                {
                    summaryValue_ = count;
                    repaint();
                }
            }

            syncInputChips();
            syncStackCount();
            publishDests();
        }

        // Vital fans the stacked waveforms out under the unison chip; the count
        // behind that fan is engine state, so the same poll that reads every
        // other knob reads this one too. Only the unison group has a count, and
        // the read is skipped when the module is off - a disabled oscillator's
        // voice count is not what the chip is showing.
        void syncStackCount()
        {
            if (chips_.isEmpty())
                return;

            const std::string name = activePrefix() + "unison_voices";
            int voices = 0;
            if (moduleOn_ && hasEngineControl (proc_, name))
                voices = juce::roundToInt (engineRawValue (proc_, name));

            for (int i = 0; i < chips_.size(); ++i)
            {
                auto* chip = static_cast<train::Chip*> (chips_[i]);
                const bool unison = secondary_[(size_t) i].title == "UNISON";
                chip->setStack (unison ? voices : 0);
            }
        }

        void setDropHintVisible (bool on)
        {
            for (auto& c : primary_.cells)
                hint (c.comp, on);
            for (auto& group : secondary_)
                if (group.title == selectedGroup_)
                    for (auto& c : group.row.cells)
                        hint (c.comp, on);
        }

        void setShowInMatrixHandler (std::function<void()> fn)
        {
            for (auto& c : primary_.cells)
                matrix (c.comp, fn);
            for (auto& group : secondary_)
                for (auto& c : group.row.cells)
                    matrix (c.comp, fn);
        }

        // A column with no engine view (FILTER FX) is not a picture hole: the
        // editor turns its art area into a jump button into the FX page, and
        // hands in the count of chain effects that are switched on, so the
        // button says what the page holds before you go there.
        void setJumpButton (std::function<void()> jump, std::function<int()> summary)
        {
            onActivate_ = std::move (jump);
            summary_ = std::move (summary);
            if (summary_ != nullptr)
                summaryValue_ = summary_();
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (2, 1);

            // The merged column's tab strip takes the top, where a single
            // column's name-strip chip already is: the tabs are that chip, split
            // in two and made clickable.
            if (tabs_ != nullptr)
            {
                tabs_->setBounds (r.removeFromTop (kTrainTabH));
                r.removeFromTop (kTrainGap);
            }

            // Chips live at the bottom and the rows stack up from them; the
            // picture takes what is left, which is how the dock's curve works.
            auto chips = r.removeFromBottom (kTrainChipH);
            layoutChips (chips);

            auto& group = currentGroup();
            auto* groupSpec = currentGroupSpec();
            const int wantedColumns = groupSpec != nullptr ? groupSpec->columns : 0;
            const int secondaryRows = rowsNeeded (group, r.getWidth(), wantedColumns);
            auto secondary = r.removeFromBottom (secondaryRows * kTrainSecondaryH);
            if (secondaryRows > 0)
                r.removeFromBottom (kTrainGap);

            auto primary = r.removeFromBottom (kTrainPrimaryH);
            if (! primary_.cells.empty())
                r.removeFromBottom (kTrainGap);

            // The filter's input chips take their own thin strip off the
            // picture's floor - routing is the question the picture raises, so
            // the answer sits against its bottom edge.
            if (! inputChips_.isEmpty())
            {
                auto strip = r.removeFromBottom (kTrainInputH);
                r.removeFromBottom (kTrainGap);
                const int n = inputChips_.size();
                const int w = strip.getWidth() / n;
                for (int i = 0; i < n; ++i)
                    inputChips_[i]->setBounds (strip.getX() + i * w,
                                               strip.getY(), w - 2, strip.getHeight());
            }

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
                layoutRow (group, secondary, kTrainSecondaryH, wantedColumns);

            // Vital brackets an oscillator's TRANSPOSE and TUNE under one
            // "PITCH" frame, which is how its pitch control reads as a single
            // thing at a glance rather than as two knobs that happen to sit
            // next to each other. The same two parameters open our primary row,
            // so the same bracket goes around them - measured here, after the
            // row has been laid out, because only then are the two rectangles
            // real. Read by paint(); nothing else depends on it.
            pitchGroup_ = {};
            const bool bracketed = primary_.cells.size() >= 2 && spec_.title.startsWith ("OSC");
            for (auto& c : primary_.cells)
                if (auto* knob = dynamic_cast<KnobCell*> (c.comp))
                    knob->setCaptionHidden (false);

            if (bracketed)
            {
                pitchGroup_ = primary_.cells[0].comp->getBounds()
                                  .getUnion (primary_.cells[1].comp->getBounds());
                for (int i = 0; i < 2; ++i)
                    if (auto* knob = dynamic_cast<KnobCell*> (primary_.cells[(size_t) i].comp))
                        knob->setCaptionHidden (true);
            }

            // Only the selected group's cells are on screen. Every group was
            // built with its own cells, and laying out one group does not move
            // the others - so a group that shares a row position with the
            // selected one stayed visible underneath it. Two groups, two sets
            // of knobs stacked on the same pixels, and the one on top was
            // whatever happened to be added last.
            for (auto& candidate : secondary_)
            {
                const bool isCurrent = groupSpec != nullptr && &candidate == groupSpec;
                for (auto& c : candidate.row.cells)
                    c.comp->setVisible (isCurrent);
            }
        }

        void mouseEnter (const juce::MouseEvent& e) override { updateHover (e); }
        void mouseMove (const juce::MouseEvent& e) override { updateHover (e); }
        void mouseExit (const juce::MouseEvent&) override
        {
            setHover (false);
            setMouseCursor (juce::MouseCursor::NormalCursor);
        }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (moddrag::traceEnabled())
                moddrag::trace ("jump       mouseUp at " + e.position.toString()
                                + "  art " + chainArt_.toString()
                                + "  handler " + (onActivate_ ? "yes" : "no"));
            if (onActivate_ != nullptr && chainArt_.contains (e.position.toInt()))
                onActivate_();
        }

        void paint (juce::Graphics& g) override
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (full, 5.0f);
            g.setColour (accent_.base.withAlpha (moduleOn_ ? 0.35f : 0.12f));
            g.drawRoundedRectangle (full, 5.0f, 1.0f);

            // No engine view to draw (FILTER FX): the module has no picture of
            // its own, so the area is the jump button into the FX page - the
            // schematic this used to draw read as a broken picture, and the
            // "what is in the effects chain" question had no answer on screen.
            if (view_ == nullptr)
            {
                if (onActivate_ != nullptr && chainArt_.getHeight() > 24)
                    paintJumpButton (g);
                else if (chainArt_.getHeight() > 24)
                    paintChainArt (g);
            }

            paintPitchBracket (g);
        }

        // The bracket around an oscillator's two pitch knobs.
        //
        // Vital draws a joint control as a frame with the caption on its top
        // edge; we have no room above the row, but we do have the caption strip
        // *under* the two knobs - 11px that would otherwise be spent on the
        // words "TRANS" and "TUNE", which say less together than "PITCH" says
        // for the pair. So the strip is replaced by one caption spanning both
        // cells, with a tick dropping from each end. The two knobs then read as
        // the single pitch control they are.
        void paintPitchBracket (juce::Graphics& g)
        {
            if (pitchGroup_.isEmpty())
                return;

            auto r = pitchGroup_.toFloat().reduced (1.0f, 0.0f);
            auto line = r.removeFromBottom (osui::metrics::kKnobLabel);
            if (line.getHeight() < 6.0f || line.getWidth() < 40.0f)
                return;

            const bool live = moduleOn_ && onSwitch_ != nullptr;
            g.setColour (accent_.base.withAlpha (live ? 0.6f : 0.2f));

            // One tick at each end, framing the pair.
            g.drawHorizontalLine ((int) line.getY(), line.getX(), line.getX() + 3.0f);
            g.drawHorizontalLine ((int) line.getY(), line.getRight() - 3.0f, line.getRight());

            g.setFont (juce::FontOptions (8.0f, juce::Font::bold));
            g.drawText ("PITCH", line, juce::Justification::centred, false);
        }

    private:
        void paintJumpButton (juce::Graphics& g)
        {
            auto r = chainArt_.toFloat().reduced (4.0f);

            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (accent_.base.withAlpha (hover_ ? 0.85f : 0.30f));
            g.drawRoundedRectangle (r, 5.0f, 1.0f);

            g.setColour (accent_.base.withAlpha (hover_ ? 1.0f : 0.75f));
            g.setFont (osui::labelFont (11.0f));
            g.drawText ("FX", r.withHeight (16.0f), juce::Justification::centred, true);

            // The count is the summary: how many of the chain's effects are
            // switched on. An empty chain says so with a dash instead of a
            // zero, which would not say whether the button worked.
            auto middle = r.withTrimmedTop (16.0f).withTrimmedBottom (18.0f);
            g.setColour (hover_ ? osui::kHeadingText : osui::kBodyText);
            g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
            g.drawText (summaryValue_ > 0 ? juce::String (summaryValue_) : juce::String ("--"),
                        middle, juce::Justification::centred, true);

            auto foot = r.removeFromBottom (18.0f);
            g.setColour (osui::kBodyText.withAlpha (hover_ ? 0.95f : 0.55f));
            g.setFont (osui::labelFont (9.0f));
            g.drawText ("OPEN >", foot, juce::Justification::centred, true);
        }

        // The pre-button fallback: a column with no view and no jump handler
        // still should not read as a hole.
        void paintChainArt (juce::Graphics& g)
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

        void updateHover (const juce::MouseEvent& e)
        {
            setHover (onActivate_ != nullptr && chainArt_.contains (e.position.toInt()));
            setMouseCursor (hover_ ? juce::MouseCursor::PointingHandCursor
                                   : juce::MouseCursor::NormalCursor);
        }

        void setHover (bool on)
        {
            if (on == hover_)
                return;
            hover_ = on;
            repaint();
        }

    public:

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
                if (group.title == selectedGroup_)
                    dump (group.row);
            for (int i = 0; i < (int) secondary_.size() && i < chips_.size(); ++i)
                moddrag::trace ("colchip   " + secondary_[(size_t) i].title
                                + "  screen " + chips_[i]->getScreenBounds().toString());
            for (int i = 0; i < (int) spec_.inputToggles.size() && i < inputChips_.size(); ++i)
                moddrag::trace ("inputchip  " + juce::String (spec_.inputToggles[(size_t) i].first)
                                + "  screen " + inputChips_[i]->getScreenBounds().toString());
            if (tabs_ != nullptr)
            {
                const int n = juce::jmax (1, (int) spec_.tabs.size());
                const int w = tabs_->getWidth() / n;
                for (int i = 0; i < (int) spec_.tabs.size(); ++i)
                    moddrag::trace ("pairtab  " + spec_.tabs[(size_t) i].first
                                    + "  screen " + juce::Rectangle<int> (
                                        tabs_->getScreenX() + i * w,
                                        tabs_->getScreenY(), w, tabs_->getHeight()).toString());
            }
        }

        // The selection changed, so what is on screen changed with it.
        void invalidateDests() { dumpedDests_ = false; }

        const juce::String& title() const { return spec_.title; }
        ControlSwitch* onSwitch() { return paired_ ? nullptr : onSwitch_.get(); }

    private:
        struct Cell
        {
            juce::Component* comp = nullptr;
            SyncCell* sync = nullptr;
            std::string name;
        };
        struct Row
        {
            std::vector<Cell> cells;
        };

        // A secondary group: the chip's label, the row it shows, and how many
        // knobs that row puts side by side (0 = derive it from the width).
        struct Group
        {
            juce::String title;
            Row row;
            int columns = 0;
        };

        // Builds the whole row set against the active tab's prefix. Called on
        // construction and again whenever the tab changes: the old cells are
        // torn down and the new ones are named for the other module, which is
        // why the specs carry index-free names.
        void buildRows()
        {
            cells_.clear();
            primary_.cells.clear();
            secondary_.clear();

            const std::string prefix = activePrefix();
            onSwitch_.reset();
            if (hasEngineControl (proc_, prefix + "on"))
                onSwitch_ = std::make_unique<ControlSwitch> (proc_, prefix + "on", accent_.base);

            buildRow (withPrefix (prefix, spec_.primary), primary_);

            for (const auto& group : spec_.secondary)
            {
                secondary_.push_back (Group { group.title, Row(), group.columns });
                buildRow (withPrefix (prefix, group.params), secondary_.back().row);
            }
        }

        std::string activePrefix() const
        {
            if (paired_ && activeTab_ >= 0 && activeTab_ < (int) spec_.tabs.size())
                return spec_.tabs[(size_t) activeTab_].second;
            // An unpaired column has no tab to pick the prefix, so it comes from
            // its own enable parameter: "osc_1_on" -> "osc_1_". Returning the
            // empty string here (the old behaviour) made buildRows() look up
            // "on", find nothing, and silently drop the enable switch that the
            // constructor had just built.
            const std::string& stem = spec_.onParam;
            if (stem.size() > 2 && stem.compare (stem.size() - 2, 2, "on") == 0)
                return stem.substr (0, stem.size() - 2);
            return std::string();
        }

        // The two halves of the tab strip's job: selecting decides what the
        // column edits, toggling switches that module in and out.
        void selectTab (int index)
        {
            if (index == activeTab_ || index < 0 || index >= (int) spec_.tabs.size())
                return;
            activeTab_ = index;

            // The rows are named after the tab, so the whole set is rebuilt;
            // the picture follows the same move and then the poll refills both.
            buildRows();
            applyAlpha();
            selectedGroup_ = firstNonEmptyGroup();
            refreshChips();
            syncTabState();
            if (view_ != nullptr)
                if (auto* fr = dynamic_cast<FilterResponseView*> (view_.get()))
                    fr->setActiveFilter (activeTab_ + 1);
            syncFromEngine();
            resized();
        }

        void toggleTab (int index)
        {
            if (index < 0 || index >= (int) spec_.tabs.size())
                return;
            const std::string param = spec_.tabs[(size_t) index].second + "on";
            if (! hasEngineControl (proc_, param))
                return;
            const bool now = engineRawValue (proc_, param) >= 0.5f;
            proc_.setControlValue (param, (vital::mono_float) (now ? 0.0f : 1.0f));
            syncFromEngine();
        }

        static juce::StringArray tabLabels (const ColumnSpec& spec)
        {
            juce::StringArray out;
            for (const auto& tab : spec.tabs)
                out.add (tab.first);
            return out;
        }

        // The dots are engine state, so the strip is refreshed on the same
        // poll as everything else. The column's own enable is the active
        // tab's, which is what the alpha and the border read.
        void syncTabState()
        {
            if (paired_)
            {
                for (int i = 0; i < (int) spec_.tabs.size(); ++i)
                    tabs_->setOn (i, engineRawValue (proc_, spec_.tabs[(size_t) i].second + "on") >= 0.5f);
                tabs_->setActive (activeTab_);
            }
        }

        bool activeOn() const
        {
            if (paired_)
            {
                if (activeTab_ < 0 || activeTab_ >= (int) spec_.tabs.size())
                    return true;
                return engineRawValue (proc_, spec_.tabs[(size_t) activeTab_].second + "on") >= 0.5f;
            }
            return onSwitch_ == nullptr || onSwitch_->getToggleState();
        }

        void buildRow (const std::vector<std::string>& names, Row& row)
        {            for (const auto& name : names)
            {
                // The module's own on switch rides in the tab strip (or the
                // name strip), never in a row; a spec that lists it by mistake
                // is skipped rather than drawn as a knob.
                if (name == spec_.onParam || name == activePrefix() + "on"
                    || ! hasEngineControl (proc_, name))
                    continue;

                const auto* d = detailsFor (name);
                if (d == nullptr)
                    continue;

                Cell cell;
                cell.name = name;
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
                if (! group.row.cells.empty())
                    return group.title;
            return juce::String();
        }

        void refreshChips()
        {
            chips_.clear();
            for (auto& group : secondary_)
            {
                auto* chip = new train::Chip (group.title, accent_.base);
                chip->onClick = [this, chip, &group]
                {
                    selectedGroup_ = group.title;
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
                if (secondary_[i].title == selectedGroup_)
                    return (int) i;
            return 0;
        }

        Row& currentGroup()
        {
            static Row empty;
            if (secondary_.empty())
                return empty;
            return secondary_[(size_t) selectedIndex()].row;
        }

        // The selected group as a whole, for the one caller that needs more
        // than its cells: the layout asks how many columns the group wants.
        Group* currentGroupSpec()
        {
            if (secondary_.empty())
                return nullptr;
            return &secondary_[(size_t) selectedIndex()];
        }

        // How many knobs a row puts side by side. A group may name the number
        // itself (Group::columns) when the width-derived answer would make the
        // dials too small to read; zero means "work it out from the width",
        // which is one knob per ~26px.
        static int columnsFor (const Row& row, int width, int wanted)
        {
            const int n = (int) row.cells.size();
            if (n <= 0)
                return 1;
            if (wanted > 0)
                return juce::jlimit (1, n, wanted);
            return juce::jlimit (1, n, juce::jmax (1, width / 26));
        }

        // How many grid rows this group needs at the column's width. The rows
        // are fixed-n, so the count comes from the columns the width allows:
        // at least one column, at most one row per cell.
        int rowsNeeded (const Row& row, int width, int wanted = 0) const
        {
            const int n = (int) row.cells.size();
            if (n <= 0)
                return 0;
            const int cols = columnsFor (row, width, wanted);
            return (n + cols - 1) / cols;
        }

        void layoutRow (const Row& row, juce::Rectangle<int> area, int cellH, int wanted = 0)
        {
            const int n = (int) row.cells.size();
            if (n <= 0 || area.getWidth() <= 0)
                return;
            const int cols = columnsFor (row, area.getWidth(), wanted);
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

        // The filter's input chips: one per source, lit when that source's
        // destination routes through this filter. Clicking flips the bit the
        // same write vital's filter chips make - through the destination
        // parameter, so the MIX-style routing and these chips can never
        // disagree.
        void buildInputChips()
        {
            if (spec_.inputToggles.empty())
                return;
            for (const auto& toggle : spec_.inputToggles)
            {
                auto* chip = new train::Chip (toggle.first, accent_.base);
                chip->setTooltip ("Route " + juce::String (toggle.second)
                                          .replace ("_destination", "")
                                  + " into the active FILTER");
                chip->onClick = [this, toggle]
                {
                    const int filterIndex = activeFilterIndex();
                    const int current = juce::roundToInt (
                        engineRawValue (proc_, toggle.second));
                    const bool on = ! destinationUsesFilter (current, filterIndex);
                    proc_.setControlValue (toggle.second, (vital::mono_float)
                        toggleSourceDestination (current, filterIndex, on));
                    syncInputChips();
                };
                addAndMakeVisible (chip);
                inputChips_.add (chip);
            }
            syncInputChips();
        }

        void syncInputChips()
        {
            const int filterIndex = activeFilterIndex();
            for (int i = 0; i < (int) spec_.inputToggles.size() && i < inputChips_.size(); ++i)
            {
                const int destination = juce::roundToInt (
                    engineRawValue (proc_, spec_.inputToggles[(size_t) i].second));
                static_cast<train::Chip*> (inputChips_[i])->setSelected (
                    destinationUsesFilter (destination, filterIndex));
            }
        }

        // Which filter the input chips and the picture talk about: the active
        // tab on a merged column, otherwise the index in the old title (kept
        // for a lone FILTER column should one ever be built that way).
        int activeFilterIndex() const
        {
            if (paired_)
                return activeTab_ + 1;
            return spec_.title.endsWith ("2") ? 2 : 1;
        }

        // The oscillator's distortion amount dial names its current behaviour
        // (vital's trick); the wiring here is the only place that knows which
        // cell carries the amount and which the type it echoes.
        void wireDistortionCaption()
        {
            // The oscillator's distortion amount dial names its current
            // behaviour (vital's trick). Only the oscillators have one, and the
            // merged filter column's rows are the only ones whose names are
            // stamped at build time, so the prefix comes from the row itself.
            for (auto& group : secondary_)
                for (auto& c : group.row.cells)
                    if (c.name.size() > 18
                        && c.name.compare (0, 4, "osc_") == 0
                        && c.name.compare (c.name.size() - 18, 18, "distortion_amount") == 0)
                        if (auto* knob = dynamic_cast<KnobCell*> (c.comp))
                        {
                            const std::string prefix = c.name.substr (
                                0, c.name.size() - std::string ("distortion_amount").size());
                            const int digits = juce::String (prefix)
                                                   .trimCharactersAtStart ("osc_")
                                                   .getIntValue();
                            if (digits >= 1 && digits <= 3)
                                knob->setCaptionFollowsEnum (prefix + "distortion_type",
                                                             digits - 1);
                        }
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
                for (auto& c : group.row.cells)
                    c.comp->setAlpha (a);
        }

        ErraSynthAudioProcessor& proc_;
        ColumnSpec spec_;
        std::unique_ptr<EngineView> view_;
        Accent accent_;
        std::unique_ptr<ControlSwitch> onSwitch_;

        juce::OwnedArray<juce::Component> cells_;
        juce::OwnedArray<juce::Component> chips_;
        juce::OwnedArray<juce::Component> inputChips_;
        // The merged column's tab strip (null on every single-module column).
        std::unique_ptr<train::PairTabs> tabs_;
        bool paired_ = false;
        int activeTab_ = 0;
        Row primary_;
        std::vector<Group> secondary_;
        juce::String selectedGroup_;
        juce::Rectangle<int> chainArt_;
        // The TRANSPOSE + TUNE pair of an oscillator, wrapped in one "PITCH"
        // bracket. Empty for every other column. See resized().
        juce::Rectangle<int> pitchGroup_;
        std::function<void()> onActivate_;
        std::function<int()> summary_;
        int summaryValue_ = 0;
        bool hover_ = false;
        bool moduleOn_ = true;
        bool dumpedDests_ = false;

        static constexpr int kTrainGap = 3;
        static constexpr int kTrainPrimaryH = 46;   // dial 35 + caption 11
        static constexpr int kTrainSecondaryH = 38; // dial 27 + caption 11
        static constexpr int kTrainChipH = 24;
        static constexpr int kTrainInputH = 16;
        static constexpr int kTrainTabH = 22;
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
            // The name strip's rectangles, published from the poll rather than
            // from resized(): resized() runs during layout, when the strip is
            // not on screen yet and the guard would drop every line.
            if (moddrag::traceEnabled() && isShowing())
                for (int i = 0; i < stripChips_.size(); ++i)
                    if (stripChips_[i]->isShowing())
                        moddrag::trace ("namechip  " + stripChips_[i]->getName()
                                        + "  screen "
                                        + stripChips_[i]->getScreenBounds().toString());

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

        // The FILTER FX column has no picture of its own: the editor turns it
        // into a jump button into the FX page. Which page that is, and how the
        // chain's live count is read, are the editor's business; this only
        // finds the column and hands the callbacks over.
        void setFxFxJumpHandler (std::function<void()> jump, std::function<int()> summary)
        {
            for (auto& c : columns_)
                if (c->title() == "FILTER FX")
                    c->setJumpButton (std::move (jump), std::move (summary));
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
                const int wide = wideCount();
                const int w = widths_[(size_t) i] + (i < wide ? slack / wide : 0);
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
            if (! spec.tabs.empty())
                return std::make_unique<FilterResponseView> (proc_, 1);
            return nullptr;     // FILTER FX: the column draws the chain art
        }

        void buildNameStrip()
        {
            for (auto& c : columns_)
            {
                // Clickable: the name chip toggles its module (see below). The
                // third argument used to be false, which is what made the strip
                // inert - a Chip with it off sets setInterceptsMouseClicks(
                // false, false) and never sees a press at all, so an onClick
                // assigned afterwards could not fire.
                auto* chip = new train::Chip (c->title(), c->title().startsWith ("FILTER")
                                                            ? kAccentFilter.base
                                                            : kAccentOsc.base, true);
                stripChips_.add (chip);
                chip->setName (c->title());
                addAndMakeVisible (chip);
            }
            // The enable switches sit on top of their chips, right-aligned, the
            // way a panel's header used to carry them.
            for (auto& c : columns_)
                if (auto* s = c->onSwitch())
                    addAndMakeVisible (s);

            // The name chip is the module's handle, so clicking it toggles the
            // module - the same thing the little switch on its right edge does,
            // and what the name strip is for on every synth that has one. The
            // switch stays because it also *shows* the state; the chip is the
            // bigger target for the same action.
            //
            // It writes the parameter rather than nudging the switch: the
            // switch's own onClick is what writes, and setToggleState does not
            // run it, so going through the control value keeps one write path.
            for (int i = 0; i < (int) columns_.size() && i < stripChips_.size(); ++i)
            {
                auto* chip = static_cast<train::Chip*> (stripChips_[i]);
                chip->onClick = [this, i]
                {
                    auto* s = columns_[(size_t) i]->onSwitch();
                    if (s == nullptr)
                        return;
                    const bool on = engineRawValue (proc_, s->paramName()) >= 0.5f;
                    proc_.setControlValue (s->paramName(), (vital::mono_float) (on ? 0.0f : 1.0f));
                };
            }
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
                const int w = widths_[(size_t) i] + (i < wideCount() ? slackPerWide() : 0);
                stripChips_[i]->setBounds (x, area.getY() + 1, w - 2, area.getHeight() - 2);

                // The enable dot sits at the LEFT edge, beside the name, which
                // is where Vital puts it and what makes it read as "this
                // module" rather than as a control belonging to whatever is
                // over on the right. The name chip is inset to clear it, so the
                // two never fight for the same pixels - the dot is the state
                // readout, the chip is the big toggle target.
                if (auto* s = columns_[(size_t) i]->onSwitch())
                {
                    const int d = juce::jmin (15, area.getHeight() - 6);
                    s->setBounds (juce::Rectangle<int> (d, d).withCentre (
                        { x + 2 + d / 2, area.getCentreY() }));
                    stripChips_[i]->setBounds (x + 2 + d + 3, area.getY() + 1,
                                               w - 2 - d - 5, area.getHeight() - 2);
                }
                x += w + kTrainGap;
            }
        }

        // The slack the column row hands the widest columns; the strip has to
        // agree with it or the switches drift off their chips.
        int slackPerWide() const
        {
            int widthsTotal = 0;
            for (int w : widths_)
                widthsTotal += w;
            const int gapTotal = ((int) columns_.size() - 1) * kTrainGap;
            auto r = getLocalBounds().reduced (3, 0);
            const int slack = juce::jmax (0, r.getWidth() - gapTotal - widthsTotal);
            return wideCount() > 0 ? slack / wideCount() : 0;
        }

        // How many leading columns take a share of the leftover width. The
        // oscillators are the ones that can use it (their rows have the most
        // knobs); everything after them keeps its sketch width.
        int wideCount() const
        {
            int n = 0;
            for (const auto& spec : sourceColumns())
                if (spec.title.startsWith ("OSC"))
                    ++n;
            return juce::jmax (1, n);
        }

        ErraSynthAudioProcessor& proc_;
        std::vector<std::unique_ptr<ModuleColumn>> columns_;
        juce::OwnedArray<juce::Component> stripChips_;
        std::vector<int> widths_;

        static constexpr int kTrainGap = 4;
        static constexpr int kTrainNameH = 26;
    };
}
