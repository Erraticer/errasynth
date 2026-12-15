#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "ControlCells.h"
#include "ModDrag.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "Shapes.h"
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
        // How much shorter the unison ladder is than the chip's own box, 3px of
        // air top and bottom. It was 6 when chips were 24px; when the strip band
        // dropped to 16 (see ModuleColumn::kTrainChipH) 6 left the ladder about
        // 9px tall and its five bars read as one smudge. 4 keeps the top bar
        // near 11px - the height the ladder was drawn at in the taller band -
        // without welding it to the pill's outline.
        static constexpr float kChipLadderInset = 4.0f;

        // One selectable chip at the bottom of a column, or in the name strip.
        class Chip : public juce::Component,
                     public juce::SettableTooltipClient
        {
        public:
            Chip (juce::String text, ostheme::ThemeColour accent, bool toggleable = true)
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

            // The group chip's label is state rather than a constructor
            // argument: it names whichever group is currently below it, so it
            // changes every time the menu is used. Nothing else about a chip is
            // mutable, which is why this is the only setter besides the stack.
            void setText (juce::String text)
            {
                if (text == text_)
                    return;
                text_ = std::move (text);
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

            // How wide the label wants to be. The row divides the column's width
            // by the number of chips, which made three chips read as one long
            // bar: equal widths, no gaps, and the outer two welded to the
            // column's edges. Asking each chip for the width its own text needs
            // lets the row hand out proportional widths instead, and a pill that
            // is only as wide as its word reads as a button.
            int preferredWidth() const
            {
                const juce::Font f = osui::labelFont (10.0f);
                return (int) std::ceil (f.getStringWidthFloat (text_)) + kPillPadX * 2;
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                // Pill, not a rounded rect: the corner radius is half the height,
                // so the ends are true semicircles however tall the row gets.
                const float pill = r.getHeight() * 0.5f;

                // The selected chip is filled and outlined; the rest are flat
                // text on nothing. Three outlined boxes side by side read as a
                // segmented control - a strip you scan - whereas one lit pill
                // among quiet labels reads as a choice that was made.
                //
                // Under neu the outline goes and the fill becomes a raised
                // block: the same treatment paintGroups() and paintPill() give
                // a chosen tab, so a name chip, a router chip and a group
                // segment are all one drawing with one meaning. The language
                // has no outlines (NeuStyle.h) - a border is neither a shape
                // nor a colour, which is what the whole style is made of.
                if (selected_)
                {
                    if (neu::on())
                        neu::raised (g, r, pill, accent_.withAlpha (0.22f), 0.6f);
                    else
                    {
                        g.setColour (accent_.withAlpha (0.22f));
                        g.fillRoundedRectangle (r, pill);
                        g.setColour (accent_.withAlpha (0.80f));
                        g.drawRoundedRectangle (r, pill, 1.0f);
                    }
                }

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
                    barsArea = barsArea.withSizeKeepingCentre (blockW,
                                                              barsArea.getHeight() - kChipLadderInset);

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

                g.setColour (selected_ ? osui::kHeadingText : osui::kBodyText.withAlpha (0.85f));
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
            ostheme::ThemeColour accent_;
            bool toggleable_;
            bool selected_ = false;
            int stack_ = 0;

            // Room to the left and right of the label inside the pill. Without
            // it a pill that is exactly as wide as its text has its letters
            // touching the curved ends.
            static constexpr int kPillPadX = 8;
        };

        //  The FILTER column's sixth cell: a switch that swaps the five dials
        //  beside it between the filter's own controls and the formant model's
        //  five.
        //
        //  It is NOT a parameter - there is no engine control behind it - so it
        //  must not wear a knob, and it must not wear a chip either: the row it
        //  sits in is a grid of dials, and a pill in that cell would read as a
        //  menu belonging to the row rather than as one of its controls. It is
        //  drawn as the smallest thing in the column that still says "switch":
        //  a track and a knob, with a caption in the same 11px strip every dial
        //  under it keeps for its own label, so the grid's rhythm holds.
        //
        //  What it switches is a page, not a value: six of the engine's filter
        //  parameters are only read by the formant model, and a column that
        //  offered all eleven at once would be ten dials at 40px. Vital solves
        //  the same problem by hiding the five, which leaves the reader with a
        //  dial that has quietly disappeared; a switch that says where it went
        //  is the same space and one fewer question.
        class FormantFlip : public juce::Component,
                            public juce::SettableTooltipClient
        {
        public:
            explicit FormantFlip (ostheme::ThemeColour accent) : accent_ (accent)
            {
                setInterceptsMouseClicks (true, false);
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
                setTooltip ("FORMANT - show the formant model's controls");
            }

            std::function<void()> onClick;

            void setOn (bool on)
            {
                if (on == on_)
                    return;
                on_ = on;
                setTooltip (on ? "Back to the filter's own controls"
                               : "FORMANT - show the formant model's controls");
                repaint();
            }

            bool isOn() const { return on_; }

            void mouseEnter (const juce::MouseEvent&) override { repaint(); }
            void mouseExit (const juce::MouseEvent&) override { repaint(); }

            void mouseUp (const juce::MouseEvent& e) override
            {
                if (e.mouseWasDraggedSinceMouseDown() || ! contains (e.getPosition()))
                    return;
                if (onClick)
                    onClick();
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                auto r = getLocalBounds();
                auto caption = r.removeFromBottom (osui::metrics::kKnobLabel);

                //  30x15 in a cell 83px wide and 49 tall: wide enough to hit,
                //  small enough that it reads as a switch beside five dials
                //  rather than as a sixth dial.
                auto track = r.toFloat().withSizeKeepingCentre (30.0f, 15.0f);
                const float radius = track.getHeight() * 0.5f;

                neu::inset (g, track, radius, osui::kWidgetBg, 0.7f);

                if (! neu::on())
                {
                    //  The recess is only a shape in the neumorphic skin; in the
                    //  flat one the track needs its own tint or it is the
                    //  column's own colour and the knob floats on nothing.
                    g.setColour (on_ ? accent_.withAlpha (0.24f)
                                     : osui::kBodyText.withAlpha (0.13f));
                    g.fillRoundedRectangle (track.reduced (1.0f), radius - 1.0f);
                }

                const float d = track.getHeight() - 4.0f;
                const auto knob = juce::Rectangle<float> (d, d).withCentre (
                    { on_ ? track.getRight() - 2.0f - d * 0.5f
                          : track.getX() + 2.0f + d * 0.5f,
                      track.getCentreY() });

                juce::Colour ink = on_ ? (juce::Colour) accent_
                                       : osui::kBodyText.withAlpha (0.45f);
                if (isMouseOver())
                    ink = ink.brighter (0.12f);
                neu::raisedDisc (g, knob, ink, 0.7f);

                g.setColour (on_ ? osui::kHeadingText : osui::kBodyText.withAlpha (0.85f));
                g.setFont (osui::labelFont (9.0f));
                g.drawText ("FORMANT", caption, juce::Justification::centred, false);
            }

        private:
            ostheme::ThemeColour accent_;
            bool on_ = false;
        };

        // The tab strip of a merged column (FILTER 1 | FILTER 2). Each tab is
        // half the strip: its label selects what the column edits, and the dot
        // on the right switches that module in and out - the two jobs the
        // name-strip switch does for every other column, both of which this
        // column has to do twice.
        //
        // "Half the strip" was literal, and that was the problem. The column is
        // 200px wide, so each tab was drawn as a 100px rounded box holding a
        // 9-character label: two large empty shells that read as a segmented
        // control competing with the real tab strip at the top of the window.
        // A tab here is a label with a power dot, not a pane of glass - so it
        // is sized to its own text (the same asked-for width the group Chip
        // uses) and the pair sits left, with the rest of the row left quiet.
        class PairTabs : public juce::Component
        {
        public:
            PairTabs (ostheme::ThemeColour accent, juce::StringArray labels) : accent_ (accent)
            {
                setInterceptsMouseClicks (true, false);
                tabs_ = std::move (labels);
                on_.resize ((size_t) tabs_.size(), true);
            }

            // A tab body was clicked: hand over the index to edit.
            std::function<void (int)> onSelect;
            // A dot was clicked: flip that module's enable switch.
            std::function<void (int)> onToggle;

            // A merged column's tabs carry a power dot per module. The group
            // selector reuses this strip for its WAVETABLE / UNISON / MORPH
            // choice, where there is nothing to switch on and off - a group is
            // a view of the same parameters, not a module that can be bypassed -
            // so it turns the dot off and each tab is then the whole hit area.
            void setDotsVisible (bool on)
            {
                if (on == dotsVisible_)
                    return;
                dotsVisible_ = on;
                repaint();
            }

            // Draw each tab as a half of one strip: the lamp the name-strip
            // switch next door draws (ControlSwitch::paintLamp, at the same
            // size and the same offset from the left edge), then the label
            // centred in that half.
            //
            // This is the merged FILTER column's header. FILTER 1 and FILTER 2
            // are two modules of one kind, so that header is the oscillator's
            // name row twice over - a lamp and a name - and the two names have
            // to sit in the one row the column pays for. The pill language the
            // strip used before put each dot on the *right* of a rounded box
            // and read as a segmented control, which is what the column's own
            // TYPE | FORMANT row already is; one page cannot say "either/or"
            // with two different widgets.
            //
            // Off by default, so the group selector and any in-column tabs keep
            // the language they had.
            void setLampDots (bool on)
            {
                if (on == lamps_)
                    return;
                lamps_ = on;
                resized();
                repaint();
            }

            void setActive (int index)
            {
                // Groups-as-content mode: the one thing on this strip is the
                // group line, so the caller's "active" means the active group.
                // Without this the strip would draw groupActive_ (still 0) and
                // FORMANT could never look selected.
                if (groupsExternal_)
                {
                    if (index == groupActive_)
                        return;
                    groupActive_ = index;
                    repaint();
                    return;
                }
                if (index == active_)
                    return;
                active_ = index;
                repaint();
            }

            // Two axes on one strip: the module tabs, and - under each of them -
            // the groups that module shows.
            //
            // This is what the merged FILTER column has always been: FILTER 1
            // and FILTER 2, each with a TYPE and a FORMANT view. Drawn as a
            // second row it made the column's header taller than the
            // oscillators', which is what put the four pictures out of step -
            // the strip a column carries is height its waveform does not get.
            // Drawn as a *second line inside each tab* it costs no height at
            // all, and every column's header is still one strip: an oscillator
            // has one module tab over three groups, FILTER has two over two,
            // and both read as the same widget.
            //
            // The group line is a segmented row: the active group is the lit
            // segment, the others are labels waiting to be picked, exactly the
            // language the outer row uses. `labels` empty means "no second
            // line", which is what a column with a single group gets.
            void setGroups (const juce::StringArray& labels)
            {
                groups_ = labels;
                if (groupActive_ >= (int) groups_.size())
                    groupActive_ = 0;
                resized();
                repaint();
            }

            // Turn this strip into a group line and nothing else.
            //
            // The merged FILTER column wants its groups on the row under the
            // response graph, where the oscillators put WAVETABLE|UNISON|MORPH,
            // rather than squeezed into the bottom of the FILTER 1/2 pills. So
            // a second PairTabs is built for that row and put in this mode: its
            // labels (set with setGroups first) become its whole content, there
            // are no module tabs to draw, and a press anywhere in it is a group
            // pick. The tab pair up in the header stays a plain strip - it just
            // drops its group line (setGroups with an empty list), it is not
            // put in this mode, which would make it draw the groups instead of
            // FILTER 1 / FILTER 2.
            //
            // Everything keyed off hasGroups() (height, groupRect, the in-tab
            // group line, hit-testing) then falls back to the plain behaviour,
            // and paint()/mouseUp() take the groups-as-content branch.
            void setGroupsExternal (bool external)
            {
                if (external == groupsExternal_)
                    return;
                groupsExternal_ = external;
                resized();
                repaint();
            }

            bool groupsAreExternal() const { return groupsExternal_; }

            // Draw the groups as a row of separate pills rather than as one
            // track with segments in it.
            //
            // Both shapes are legitimate and the train uses both: the filter's
            // TYPE | FORMANT is a track - two halves of one either/or - while
            // the oscillator's WAVETABLE | UNISON | MORPH is three pills, which
            // is what they were when they were the column's tabs and is how
            // vital draws them. Handing the oscillator's groups to a group strip
            // silently restyled them as a track, so the strip has to be told
            // which of the two languages this row speaks.
            //
            // Only meaningful together with setGroupsExternal: it changes how
            // the external branch paints and hit-tests, and nothing else.
            void setGroupsAsTabs (bool asTabs)
            {
                if (asTabs == groupsAsTabs_)
                    return;
                groupsAsTabs_ = asTabs;
                resized();
                repaint();
            }

            bool groupsAreTabs() const { return groupsAsTabs_; }

            void setActiveGroup (int index)
            {
                if (index < 0 || index >= (int) groups_.size() || index == groupActive_)
                    return;
                groupActive_ = index;
                repaint();
            }

            int activeGroup() const { return groupActive_; }

            // A group segment was clicked.
            std::function<void (int)> onSelectGroup;

            void setOn (int index, bool on)
            {
                if (index < 0 || index >= (int) on_.size() || on_[(size_t) index] == on)
                    return;
                on_[(size_t) index] = on;
                repaint();
            }

            // How wide this tab wants to be: its label plus the dot's column
            // plus the padding either side of both. Measured rather than
            // divided, so "FILTER 1" and "FILTER 2" come out the same width
            // (they are the same length) without either being stretched to
            // half a column. With the dots off there is no dot column to
            // reserve, so the tab is narrower by exactly that much.
            //
            // With a group line the tab also has to be wide enough for the
            // inner segments to hold their text. paintGroups() splits the group
            // row into one equal segment per group and centres a name in each,
            // so the requirement is not the *sum* of the names - it is
            // n_segments * widest_name: the row is n wide, each slice must fit
            // its own name. Using the sum here (the first cut of this code)
            // asked for about twice the room the layout actually needed, which
            // pushed the two FILTER tabs past the column and made the second
            // one get clipped by tabRects(). See groupRowMinWidth().
            int preferredWidth (int i) const
            {
                if (i < 0 || i >= (int) tabs_.size())
                    return 0;
                const juce::Font f = osui::labelFont (11.0f);
                float textW = f.getStringWidthFloat (tabs_[i]);
                if (hasGroups())
                    textW = juce::jmax (textW, (float) groupRowMinWidth());
                return (int) std::ceil (textW) + kTabPadX * 2
                       + (dotsVisible_ ? kTabDotCol : 0);
            }

            // The strip is one row tall, or two when the tabs carry a group
            // line. The train lays this strip out at kTabStripH and lets the
            // widget say how much of that it uses, so a column without groups
            // draws exactly the height it drew before and nothing moves.
            int preferredHeight() const
            {
                // Groups-as-content: this strip is the group line and nothing
                // else, so it asks for the full line height rather than for the
                // one-row tab shape a tab pair uses. The tabs flavour wants the
                // pill height, because that is what it draws.
                if (groupsExternal_)
                    return groupsAsTabs_ ? kTabStripH - kGroupLineH - kTabGap
                                         : kGroupLineH;
                return hasGroups() ? kTabStripH : kTabStripH - kGroupLineH - kTabGap;
            }

            bool hasGroups() const { return ! groups_.isEmpty() && ! groupsExternal_; }

            // Where the group line sits inside this component. Its own little
            // backdrop is inset from the tab's edges so it reads as living
            // inside the pill rather than as a third tab beside it.
            //
            // The component is laid out at kTabStripH; the label row takes the
            // top (kTabStripH - kGroupLineH - kTabGap), the group line the
            // bottom (kGroupLineH), and the gap between them.
            juce::Rectangle<int> groupRect() const
            {
                if (! hasGroups())
                    return {};
                return getLocalBounds()
                           .removeFromBottom (kGroupLineH)
                           .reduced (kGroupInset, 0);
            }

            void resized() override
            {
                // No children to lay out - paint() and hit-testing both derive
                // their rectangles from getBounds() - but the group line's
                // geometry depends on the height, so anything cached off it
                // would have to be refreshed here. Nothing is, and this stays
                // for the repaint a resize implies.
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                // Groups-as-content mode: this strip IS the group line, moved
                // out of another strip's pills. Nothing else is drawn - there
                // are no module tabs here, the labels are the whole widget.
                if (groupsExternal_)
                {
                    // Two languages for the same row. A track with equal
                    // segments is for an either/or pair (TYPE | FORMANT); a row
                    // of separate pills is for a set you scan (WAVETABLE |
                    // UNISON | MORPH). Which one this strip speaks is set by
                    // setGroupsAsTabs.
                    if (groupsAsTabs_)
                    {
                        const auto rects = groupTabRects();
                        for (int i = 0; i < (int) rects.size(); ++i)
                        {
                            const auto labelRow = rects[(size_t) i];
                            const bool lit = i == groupActive_;
                            paintPill (g, labelRow, lit, false, false);

                            // The label the pill is for. Same font and inset the
                            // module tabs use, so the two rows of pills read as
                            // the same kind of thing when they sit one above the
                            // other.
                            g.setColour (lit ? osui::kHeadingText : osui::kBodyText);
                            g.setFont (osui::labelFont (11.0f));
                            g.drawText (groups_[i], labelRow.reduced (kTabPadX, 0),
                                        juce::Justification::centredLeft, true);
                        }
                    }
                    else
                    {
                        paintGroups (g, getLocalBounds());
                    }
                    return;
                }

                // Lamp-dot header (the merged FILTER column): two halves, each
                // a block with a lamp at its left end and a label centred in
                // what the lamp leaves. The two blocks sit edge to edge and
                // together they ARE the row - there is no gutter between them
                // and none around them.
                //
                // That is the shape the oscillators' name row has: one bar per
                // column, spanning it. This header answers the same question
                // ("which instance of this module am I on") about a column that
                // holds two of them, so it is the same bar, cut in two. Which
                // half you are editing is said by the block: the chosen one is
                // the raised accent block every other chosen thing on the page
                // draws, the other is the row's own surface, recessed.
                if (lamps_ && ! hasGroups())
                {
                    const auto rects = tabRects();
                    const int d = juce::jmin (15, getHeight() - 6);
                    const juce::Font f = osui::labelFont (10.0f);
                    for (int i = 0; i < (int) rects.size(); ++i)
                    {
                        const auto row = rects[(size_t) i];
                        const bool lit = i == active_;

                        // Drawn at tabRects()' own rectangle, so the block and
                        // the press that answers it are the same area. They
                        // were not: the block used to be only as wide as the
                        // label - about 86 of the half's 132 - and only the
                        // chosen half had one, so most of the header was a
                        // press that selected with nothing drawn to say so, and
                        // the 4px bands top and bottom answered nothing at all.
                        const auto body = row.toFloat().reduced (0.5f, 0.5f);
                        const float pill = body.getHeight() * 0.5f;

                        if (lit)
                        {
                            if (neu::on())
                                neu::raised (g, body, pill, accent_.withAlpha (0.22f), 0.6f);
                            else
                            {
                                g.setColour (accent_.withAlpha (0.22f));
                                g.fillRoundedRectangle (body, pill);
                                g.setColour (accent_.withAlpha (0.80f));
                                g.drawRoundedRectangle (body, pill, 1.0f);
                            }
                        }
                        else
                        {
                            // The half that is not in use still has to look
                            // like the other end of the same bar rather than
                            // like a hole where a block would go - a row with
                            // one block and one blank reads as a button, not
                            // as a choice - so it keeps the row's surface and
                            // is cut in rather than left out.
                            if (neu::on())
                                neu::inset (g, body, pill, osui::kWidgetBg, 0.35f);
                            else
                            {
                                g.setColour (osui::kWidgetBg);
                                g.fillRoundedRectangle (body, pill);
                            }
                        }

                        // The lamp, INSIDE the block and at its left end: same
                        // size and same offset the name strip gives its own
                        // switch (layoutStrip): d = jmin(15, rowH - 6) at x + 2,
                        // centred vertically. It is this half's power, so it
                        // belongs to the half rather than floating beside it -
                        // the block stopping short of the lamp is what made the
                        // pair read as a button and a dot instead of as one
                        // control.
                        const auto lamp = juce::Rectangle<int> (d, d).withCentre (
                            { row.getX() + 2 + d / 2, row.getCentreY() });
                        //  The same 8px disc the oscillator's name row draws
                        //  (WavetableBar::paintDot) - one lamp shape for one
                        //  meaning. This used to be ControlSwitch::paintLamp,
                        //  a 15px socket-and-bulb, and next to the oscillators'
                        //  disc it read as a different control entirely.
                        WavetableBar::paintDot (g, lamp.toFloat(), on_[(size_t) i],
                                                accent_, i == hover_);

                        // The label, centred on the half itself.
                        //
                        //  It used to be centred in what the lamp left, which is
                        //  a zone 16px wider than it needs to be on the right -
                        //  so both names sat half a lamp-column right of their
                        //  own blocks. On two blocks side by side that reads as
                        //  the pair being pushed right, the same complaint the
                        //  oscillator's name bar answers (WavetableBar::resized).
                        //
                        //  Mirroring the lamp's column costs no width: the block
                        //  is text + pad either side + one lamp column
                        //  (preferredWidth above), so trimming the same 16px on
                        //  both ends leaves exactly the text's width and puts it
                        //  on the block's centre line. The lamp ends at 2 + d
                        //  (13px at this row's 17px height), inside the 16 it is
                        //  given, so the mirror cannot run into the ink.
                        const int lampCol = kTabDotCol;
                        const auto textRow = row.withTrimmedLeft (lampCol)
                                                .withTrimmedRight (lampCol);
                        g.setColour (lit ? osui::kHeadingText : osui::kBodyText);
                        g.setFont (f);
                        g.drawText (tabs_[i], textRow, juce::Justification::centred, true);
                    }
                    return;
                }

                // Laid out left to right at each tab's own width; whatever is
                // left over stays empty. tabRects() is the single source of
                // truth so paint and hit-testing cannot drift apart. With a
                // group line the tab body is only the top row; the segments
                // live under it.
                const auto rects = tabRects();
                for (int i = 0; i < (int) rects.size(); ++i)
                {
                    // tabRects() already returns the label row: the group line
                    // (where there is one) lives below it, not inside it.
                    const auto labelRow = rects[(size_t) i];
                    paintPill (g, labelRow, i == active_, on_[(size_t) i], dotsVisible_);

                    g.setColour (i == active_ ? osui::kHeadingText : osui::kBodyText);
                    g.setFont (osui::labelFont (11.0f));
                    g.drawText (tabs_[i],
                                dotsVisible_
                                    ? labelRow.withTrimmedRight (kTabDotCol).withTrimmedLeft (kTabPadX)
                                    : labelRow.reduced (kTabPadX, 0),
                                juce::Justification::centredLeft, true);

                    // The group line, inside the tab that owns it. The
                    // segments belong to whichever module tab is active, so
                    // they are drawn inside it rather than on a line of their
                    // own: the strip stays one strip, and the module you are
                    // on is still the thing the fill says.
                    if (hasGroups() && i == active_)
                        paintGroups (g, groupRect());
                }
            }

        private:
            // One pill of a tab row: the fill the active one carries, its
            // outline, and the power dot. Shared by the module tabs and by a
            // group strip drawn as tabs, so the two cannot drift apart.
            void paintPill (juce::Graphics& g, juce::Rectangle<int> labelRow,
                            bool active, bool on, bool dots)
            {
                auto body = labelRow.toFloat().reduced (1.0f, 0.0f);
                const float pill = body.getHeight() * 0.5f;

                if (neu::on())
                {
                    // The chosen tab is a block standing out of the surface,
                    // and the others are nothing at all - this language has no
                    // outlines (NeuStyle.h), and the row already sits in its
                    // own groove where there is one. The same pair of
                    // primitives paintGroups() uses, so the two rows of pills a
                    // column can show cannot drift apart.
                    if (active)
                        neu::raised (g, body.reduced (0.5f), pill,
                                     accent_.withAlpha (on ? 0.30f : 0.18f), 0.7f);
                }
                else
                {
                    // An inactive tab carries no fill at all: only the active
                    // one is a body, and the other is a label waiting to be
                    // picked. Filling both is what made the pair read as a
                    // segmented control rather than as a choice.
                    if (active)
                    {
                        g.setColour (accent_.withAlpha (on ? 0.24f : 0.08f));
                        g.fillRoundedRectangle (body, pill);
                    }
                    g.setColour (accent_.withAlpha (active ? 0.80f : 0.25f));
                    g.drawRoundedRectangle (body, pill, 1.0f);
                }

                // The dot is the module's power: filled when the module is in
                // the sound, a hollow circle when it is switched out. A group
                // strip has no power to show, so it passes dots=false.
                if (! dots)
                    return;

                auto dot = juce::Rectangle<float> (7.0f, 7.0f)
                               .withCentre ({ body.getRight() - kTabPadX - 3.5f,
                                              body.getCentreY() });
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
            }

            // Where each group's pill sits when the groups are drawn as tabs.
            // Same left-to-right, own-width layout tabRects() uses, so the two
            // rows of pills line up with each other and hit-testing has one
            // source of truth.
            std::vector<juce::Rectangle<int>> groupTabRects() const
            {
                std::vector<juce::Rectangle<int>> out;
                const int h = preferredHeight();
                const int y = (getHeight() - h) / 2;
                const int total = getWidth();
                int x = 0;
                for (int i = 0; i < (int) groups_.size(); ++i)
                {
                    // Clipped to what is left, exactly as tabRects() does for
                    // the module row: a long group name must not draw over its
                    // neighbour or run off the column.
                    const int w = juce::jmin (preferredGroupWidth (i),
                                              juce::jmax (0, total - x));
                    out.push_back ({ x, y, w, h });
                    x += w + kTabGap;
                }
                return out;
            }

            int preferredGroupWidth (int i) const
            {
                if (i < 0 || i >= (int) groups_.size())
                    return 0;

                // Measured at the font and the inset the pill is actually
                // DRAWN with (11pt label, kTabPadX either side), not at the
                // 10pt/kGroupPadX the segmented track uses. Those two numbers
                // are not the same - 10pt "WAVETABLE" is a few pixels narrower
                // than 11pt - and the mismatch was what clipped the labels to
                // "WAVET...": a width computed from the smaller font, then
                // spent on a 16px inset inside a 11pt string.
                const juce::Font f = osui::labelFont (11.0f);
                return juce::jmax (24, (int) std::ceil (f.getStringWidthFloat (groups_[i]))
                                           + kTabPadX * 2);
            }

            // The label row's height when the strip carries a group line; the
            // rest is the gap and the group line itself. A tab without groups
            // draws one row tall and the whole thing is that row.
            int labelRowH() const { return kTabStripH - kGroupLineH - kTabGap; }

            // The width the group row needs to hold every name without
            // clipping, measured rather than guessed.
            //
            // paintGroups() splits the row into one EQUAL segment per group
            // (`w = row.getWidth() / n`) and centres a name in each segment.
            // So a segment must be at least its own name plus padding, and the
            // whole row at least n times the widest of those. The *sum* of the
            // names is not the requirement - for TYPE/FORMANT the sum is about
            // 100px while the row only needs 2 * ~70 = 140px, and asking for
            // the sum pushed the two FILTER tabs past their column.
            int groupRowMinWidth() const
            {
                if (groups_.isEmpty())
                    return 0;
                const juce::Font f = osui::labelFont (10.0f);
                int widest = 0;
                for (const auto& s : groups_)
                    widest = juce::jmax (widest,
                                         (int) std::ceil (f.getStringWidthFloat (s))
                                             + kGroupPadX * 2);
                return widest * (int) groups_.size();
            }

            void paintGroups (juce::Graphics& g, juce::Rectangle<int> row)
            {
                if (row.getHeight() < 6 || row.getWidth() < 12)
                    return;

                auto track = row.toFloat();
                const float corner = track.getHeight() * 0.5f;

                // The groove the segments sit in, and the block that stands out
                // of it. Under neu both are drawn with the same two lighting
                // primitives every other recess and ledge on the page uses
                // (NeuStyle.h), so a chooser reads as cut into the surface like
                // the wells and sockets beside it rather than as a flat wash of
                // accent - which is what it was, and what made it the fourth
                // way of saying "one of these" on one page. Flat keeps the wash
                // it always had, to the pixel.
                if (neu::on())
                    neu::inset (g, track, corner, osui::kWidgetBg, 0.45f);
                else
                {
                    g.setColour (accent_.withAlpha (0.10f));
                    g.fillRoundedRectangle (track, corner);
                }

                const int n = juce::jmax (1, (int) groups_.size());
                const int w = row.getWidth() / n;
                const juce::Font f = osui::labelFont (10.0f);
                for (int i = 0; i < (int) groups_.size(); ++i)
                {
                    auto seg = juce::Rectangle<int> (
                        row.getX() + i * w, row.getY(), w, row.getHeight());
                    const bool lit = i == groupActive_;
                    if (lit)
                    {
                        if (neu::on())
                            neu::raised (g, seg.toFloat().reduced (0.5f),
                                         seg.getHeight() * 0.5f,
                                         accent_.withAlpha (0.30f), 0.55f);
                        else
                        {
                            g.setColour (accent_.withAlpha (0.30f));
                            g.fillRoundedRectangle (seg.toFloat().reduced (0.5f),
                                                    seg.getHeight() * 0.5f);
                        }
                    }
                    //  The group's name, whether or not it is the one showing.
                    //  An unlit tab is still a tab you have to be able to read to
                    //  know there is anything to switch to; 0.60 of kBodyText put
                    //  it at 3.0:1, i.e. below the floor the tier system exists
                    //  to hold.
                    g.setColour (lit ? osui::kHeadingText : osui::kOffText);
                    g.setFont (f);
                    g.drawText (groups_[i], seg, juce::Justification::centred, true);
                }
            }

        public:

            // Hover only means something where the lamps are drawn - they light
            // up under the pointer the way the switch on the name strip does.
            // The other modes draw nothing that changes, so the tracking is off
            // rather than a repaint per mouse move.
            void mouseMove (const juce::MouseEvent& e) override
            {
                if (! lamps_)
                    return;
                const int i = hit (e);
                if (i == hover_)
                    return;
                hover_ = i;
                repaint();
            }

            void mouseExit (const juce::MouseEvent&) override
            {
                if (hover_ < 0)
                    return;
                hover_ = -1;
                repaint();
            }

            void mouseUp (const juce::MouseEvent& e) override
            {
                // Groups-as-content mode: the whole strip is the group line, so
                // any press inside it is a group pick. No module tabs live here
                // and there is nothing to toggle.
                if (groupsExternal_)
                {
                    // As tabs, each pill is its own target and the gaps between
                    // them pick nothing - the same rule the module tabs follow,
                    // and the reason the rects are measured rather than
                    // divided.
                    if (groupsAsTabs_)
                    {
                        const auto rects = groupTabRects();
                        for (int i = 0; i < (int) rects.size(); ++i)
                            if (rects[(size_t) i].contains (e.getPosition()))
                            {
                                if (onSelectGroup)
                                    onSelectGroup (i);
                                return;
                            }
                        return;
                    }

                    const int n = juce::jmax (1, (int) groups_.size());
                    const int i = juce::jlimit (0, n - 1,
                                                e.x / juce::jmax (1, getWidth() / n));
                    if (onSelectGroup)
                        onSelectGroup (i);
                    return;
                }

                // The group line is checked first: it sits inside the active
                // tab, so a hit there is a group pick and not a module pick -
                // clicking "FORMANT" must not also re-select the filter you are
                // already on.
                if (hasGroups() && e.y >= getHeight() - kGroupLineH - kTabGap)
                {
                    const auto row = groupRect();
                    if (row.contains (e.getPosition()) && onSelectGroup)
                    {
                        const int n = juce::jmax (1, (int) groups_.size());
                        const int i = juce::jlimit (0, (int) groups_.size() - 1,
                                                    (e.x - row.getX()) / juce::jmax (1, row.getWidth() / n));
                        onSelectGroup (i);
                    }
                    return;
                }

                const int i = hit (e);
                if (i < 0)
                    return;

                // The lamp-dot header wires the same two jobs the name strip
                // does: the lamp switches that module in and out, the rest of
                // the half picks it for editing. The lamp's square is the hit
                // area, exactly as it is next door.
                if (lamps_ && ! hasGroups())
                {
                    const auto row = tabRects()[(size_t) i];
                    const int d = juce::jmin (15, getHeight() - 6);
                    if (juce::Rectangle<int> (d, d).withCentre (
                            { row.getX() + 2 + d / 2, row.getCentreY() })
                            .contains (e.getPosition()))
                    {
                        if (onToggle)
                            onToggle (i);
                        return;
                    }
                    if (onSelect)
                        onSelect (i);
                    return;
                }

                // The dot sits in the last ~16px of the tab: that square is the
                // switch, the rest of the tab selects. With the dots off there
                // is no switch to reach and the whole tab selects.
                const int dotLeft = tabRects()[(size_t) i].getRight() - 16;
                if (dotsVisible_ && e.x >= dotLeft)
                {
                    if (onToggle)
                        onToggle (i);
                }
                else if (onSelect)
                {
                    onSelect (i);
                }
            }

            // Whether a press at this point would pick a group rather than a
            // module, so the caller can keep its own cursor and tooltip honest.
            bool hitsGroup (juce::Point<int> p) const
            {
                return hasGroups() && groupRect().contains (p);
            }

        private:
            // The tabs, left-aligned, each at its own preferred width. Built
            // fresh on each call - it is a handful of rectangles and the label
            // font can change with the scale factor, so caching would only add
            // a thing to invalidate.
            std::vector<juce::Rectangle<int>> tabRects() const
            {
                std::vector<juce::Rectangle<int>> out;
                out.reserve ((size_t) tabs_.size());
                const int total = getWidth();

                // The lamp-dot header: one strip cut in half. The halves abut
                // - no gap and no divider - so the pair reads as one row of the
                // column rather than as two controls standing side by side.
                // The last half takes the remainder, so the two always cover
                // the full width whatever it divides into.
                if (lamps_ && ! hasGroups())
                {
                    const int n = juce::jmax (1, (int) tabs_.size());

                    // The whole strip, not the label row.
                    //
                    // This arithmetic used to be `jmin(getHeight(), kTabStripH
                    // - kGroupLineH - kTabGap)` with the band centred, which is
                    // 16 of the strip's 24 - so the 4px above and the 4px below
                    // belonged to no rectangle at all. `hit()` therefore found
                    // nothing there and mouseUp returned without doing
                    // anything: a press on the header that neither switched nor
                    // selected, in a band you cannot see and so cannot avoid.
                    // Measured 2026-10-11 (skills 6.x, the probe reports the
                    // strip as 132x24 in a 24px row).
                    //
                    // A lamp-dot header has no group line to leave room for -
                    // the branch is `! hasGroups()` - so the half IS the strip,
                    // and the two halves IS the row: every pixel of the header
                    // is one of the two targets or the other. The blocks in
                    // paint() are drawn at this same rectangle, so what looks
                    // pressable and what answers are now the same area.
                    const int h = getHeight();
                    const int y = 0;
                    for (int i = 0; i < (int) tabs_.size(); ++i)
                    {
                        const int x0 = total * i / n;
                        const int x1 = (i + 1 == (int) tabs_.size())
                                           ? total
                                           : total * (i + 1) / n;
                        out.push_back ({ x0, y, juce::jmax (0, x1 - x0), h });
                    }
                    return out;
                }

                // The tab body is the LABEL row, not the whole strip. A strip
                // with a group line spends its bottom kGroupLineH on the
                // segments and the gap above them, so the pills have to stop
                // short of that or they would run under the group line; a strip
                // without one has no group line, but it is still handed the
                // same kTabStripH so every column's header is one height - and
                // it too draws its single row at labelRowH, centred in the top
                // of the strip rather than stretched over all of it. That is
                // what keeps an oscillator's tab and a filter's tab the same
                // size and the same y.
                const int h = hasGroups() ? labelRowH()
                                          : juce::jmin (getHeight(),
                                                        kTabStripH - kGroupLineH - kTabGap);
                const int y = hasGroups() ? 0
                                          : (getHeight() - h) / 2;
                int x = 0;
                for (int i = 0; i < (int) tabs_.size(); ++i)
                {
                    // Never let the row run off the column: the last tab is
                    // clipped to what is left rather than overlapping its
                    // neighbour.
                    const int w = juce::jmin (preferredWidth (i), juce::jmax (0, total - x));
                    out.push_back ({ x, y, w, h });
                    x += w + kTabGap;
                }
                return out;
            }

            int hit (const juce::MouseEvent& e) const
            {
                const auto rects = tabRects();
                for (int i = 0; i < (int) rects.size(); ++i)
                    if (rects[(size_t) i].contains (e.getPosition()))
                        return i;
                return -1;
            }

            ostheme::ThemeColour accent_;
            juce::StringArray tabs_;
            std::vector<bool> on_;
            int active_ = 0;
            bool dotsVisible_ = true;

            // Drawn as halves of one strip, each a lamp plus a centred label.
            // See setLampDots(). Off means the pill-and-dot language.
            bool lamps_ = false;
            // Which half the pointer is over, or -1. Only tracked when lamps_
            // is on; it feeds paintLamp's `hot`.
            int hover_ = -1;

            // The second line. Empty means the strip is a single row, which is
            // every column with one group.
            juce::StringArray groups_;
            int groupActive_ = 0;
            // The group line is drawn by another strip, not by this one. See
            // setGroupsExternal(). Kept separate from groups_ being empty so the
            // labels survive the hand-off - the external strip is built from
            // them, and a strip that forgot them could not be re-pointed back.
            bool groupsExternal_ = false;

            // Drawn as separate pills rather than as one segmented track. See
            // setGroupsAsTabs(). Only consulted in the external branch.
            bool groupsAsTabs_ = false;

            // Room either side of the label inside the pill.
            static constexpr int kTabPadX = 8;
            // The dot's own column: the 7px circle plus breathing room, carved
            // off the right of the tab so the label never runs under it.
            static constexpr int kTabDotCol = 16;
            static constexpr int kTabGap = 4;
            // The height the train hands every group strip, and the slice of it
            // the group line uses. Fixed, because every column's header has to
            // be the same height or the pictures below stop lining up - which
            // is the defect the two-row strip exists to fix.
            //
            // 34, not 22: a strip that carries a group line is TWO rows - the
            // module label and, under it, the group segments - so its height is
            // the label's + the gap + the line's, and the label needs the same
            // ~16px an oscillator's single row needs for an 11pt string. At 22
            // the label row was left with 22 - 14 - 4 = 4px and the FILTER
            // tabs' text was sliced in half vertically. An oscillator's strip
            // has no group line and asks for kTabStripH - kGroupLineH - kTabGap
            // of it (16), so it still draws one row centred and nothing about
            // the oscillators moves.
            static constexpr int kTabStripH = 34;
            static constexpr int kGroupLineH = 14;
            static constexpr int kGroupInset = 1;
            static constexpr int kGroupPadX = 4;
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

                // FILTER 1 and FILTER 2 are two modules of one kind, not two
                // views of one, so this header is the oscillator's name row
                // twice over: a lamp and a centred name in each half of it.
                // The pill-with-a-dot-on-the-right language it used before made
                // the row read as a segmented control - which is what this
                // column's TYPE | FORMANT row below the picture already is.
                tabs_->setLampDots (true);
                addAndMakeVisible (*tabs_);
            }            else if (! spec_.onParam.empty() && hasEngineControl (proc_, spec_.onParam))
            {
                onSwitch_ = std::make_unique<ControlSwitch> (proc_, spec_.onParam, accent_.base);
            }

            buildRows();
            buildInputChips();
            wireDistortionCaption();

            if (view_ != nullptr)
                addAndMakeVisible (*view_);

            // The frame bar belongs to the column now, not to the picture.
            //
            // It used to be WaveView's own child, pinned to the bottom of the
            // view's bounds. That put it 12px above the view's edge and, more to
            // the point, a full line above the filter's OSC1..SMP - those sit on
            // the strip band the *column* reserves, which is outside the view.
            // The bar could never reach them from inside the picture. On the
            // column it lays on that same band (resized() below), so an
            // oscillator's frame axis and the filter's routing chips land on one
            // line across all four columns.
            //
            // Only an oscillator has a frame axis; dynamic_cast is the test for
            // "does this view have one" - every other view (filter curve,
            // envelope, LFO, sample) leaves waveView_ null and gets no bar.
            if (auto* wave = dynamic_cast<WaveView*> (view_.get()))
            {
                waveView_ = wave;
                frameBar_ = std::make_unique<WaveFrameBar> (proc_,
                                                            wave->frameParamForBar());
                frameBar_->setHorizontal (true);
                addAndMakeVisible (*frameBar_);

                // Forwarded at call time, not captured: the page installs its
                // handler after the columns exist (setWavetableEditHandler), so
                // anything captured here would be an empty function forever.
                wave->onEditRequest = [this] (int osc)
                {
                    if (onWavetableEdit != nullptr)
                        onWavetableEdit (osc);
                };

                // ---- the wavetable's name bar moves onto the name row ------
                //  It used to sit in the picture, on a strip of its own, one
                //  line under a name row that already said "OSC 1". Both rows
                //  were mostly empty and the picture paid 17px for the second
                //  one. The bar now shares the name row with the chip, and the
                //  picture starts at the top of its box: what the bar took is
                //  what the waveform gets back.
                //
                //  The bar stays WaveView's member - the column outlives it, so
                //  the lifetime is the same either way - and its rectangle is
                //  laid out by layoutStrip() in the TRAIN, beside the name chip,
                //  because the strip is what owns that row's geometry.
                wave->handOffNameBar (*this);
                nameBar_ = &wave->nameBar();

                // ---- the strip IS the module's lamp (U2) --------------------
                //  On this row the name chip, the enable dot and the pill were
                //  three boxes saying one thing, and the dot sat on the chip's
                //  corner where it read as decoration. The bar now draws the
                //  row's plate and colours it by whether the oscillator runs.
                //
                //  The press that used to land on the dot lands on the plate:
                //  in this mode the name zone is text-sized (see
                //  WavetableBar::resized), so everything around it is bare
                //  plate, and WavetableBar::mouseDown forwards it here. The
                //  chip and the dot stay alive - the chip still names the
                //  module for the trace, the switch still owns the parameter -
                //  they are just not drawn.
                nameBar_->setWholeBar (true);
                nameBar_->onToggleModule = [this]
                {
                    auto* s = onSwitch();
                    if (s == nullptr)
                        return;

                    const bool on = engineRawValue (proc_, s->paramName()) >= 0.5f;
                    proc_.setControlValue (s->paramName(),
                                           (vital::mono_float) (on ? 0.0f : 1.0f));
                    if (nameBar_ != nullptr)
                        nameBar_->setModuleOn (! on);
                };
                if (auto* s = onSwitch())
                    nameBar_->setModuleOn (engineRawValue (proc_, s->paramName()) >= 0.5f);

                // pitch / pan / level become readout bars on the name row's
                // stripe (see kCompactH and buildCompactRow).
                buildCompactRow();
            }
            else if (auto* fr = dynamic_cast<FilterResponseView*> (view_.get()))
            {
                //  The filter fills the same stripe with its model strip
                //  instead of four readouts: it has no pitch to read out, and
                //  the strip was costing the picture 17px of curve plus an 11px
                //  caption line under it. The strip itself is unchanged - it
                //  still steps models with its arrows and opens the list on its
                //  name; only where it lives moved.
                fr->handOffNameBar (*this);
                nameBar_ = &fr->nameBar();
                nameBarInStripe_ = true;

                //  CUTOFF leaves the dial grid for a bar on the strip band - the
                //  row the oscillator spends on its frame axis. A filter's cutoff
                //  and a wavetable's frame are the same question on two columns
                //  ("where along this range am I"), so they sit on one line and
                //  are drawn by the same kind of control.
                cutoffBar_ = std::make_unique<ParamBarCell> (
                    proc_, activePrefix() + "cutoff", kAccentFilter.base, "CUTOFF");
                addAndMakeVisible (*cutoffBar_);

                //  The dial grid's sixth cell: the FORMANT switch. Built here
                //  rather than in buildRows because it is not a parameter and
                //  does not exist twice per tab - it is one control that
                //  survives a tab switch and is pointed at a different five
                //  dials. buildRows decides whether it is offered at all (see
                //  formantOffered_), which is a question about the model, and
                //  the model is per tab.
                formantFlip_ = std::make_unique<train::FormantFlip> (kAccentFilter.base);
                formantFlip_->onClick = [this] { toggleFormantPage(); };
                addChildComponent (*formantFlip_);
                syncFormantFlip();
            }

            selectedGroup_ = firstNonEmptyGroup();
            refreshChips();
            syncTabState();

            //  A column is a card, and the card was invisible to the skin
            //  designer. paint() fills it with widgetBg and outlines it with the
            //  module's accent, but neither colour was ever recorded - so the
            //  hit table answered `pageBg` for all four columns and a click on a
            //  module recoloured the page behind it while the card stayed put.
            //  That was 71% of the OSC page, the largest lie in the whole
            //  interface.
            //
            //  Face first, accent second: the face is what covers the pixels, so
            //  a click that lands on the card should name the colour that
            //  actually moves it. The accent is still one slot down the list and
            //  it is the per-module half of the answer.
            ostheme::skinSlot (*this, osui::kWidgetBg,    0);
            ostheme::skinSlot (*this, accent_.base,       1);
            //  Not the pair's second stop: paint() only uses base here, and
            //  offering a slot the card does not read is the "I changed it and
            //  nothing happened" this whole exercise is about.
        }

        //  The four parameters of an oscillator's first row, as readout bars on
        //  the name row's stripe. Serum's own labels for the first two - OCT and
        //  SEM are what an oscillator's pitch is called there, and 60px of bar
        //  fits three letters and a value, not "TRANSPOSE".
        void buildCompactRow()
        {
            //  Four bars, quarter of a column each: OCT and SEM are semitones
            //  (whole numbers), PHS and RND are where in the cycle the wavetable
            //  is read from (continuous, so no integer step).
            //  SEM (semi, i.e. semitones) and CEN (cents): transpose is counted
            //  in semitones, tune in cents. The earlier OCT/SEM pair had the two
            //  swapped (OCT read as octave, SEM as semitone).
            static const char* labels[] = { "SEM", "CEN", "PHS", "RND" };
            //  Only the two where a bare number is ambiguous: ° degrees, % of the
            //  random-phase range. Semitones and cents are already named by
            //  SEM/CEN, so a suffix there would just be repeated.
            //  Built through fromUTF8: a const char* handed to juce::String went
            //  through the local code page and printed the degree sign as "Â°".
            static const juce::String units[] = {
                {}, {}, juce::String::fromUTF8 ("\xc2\xb0"), juce::String ("%")
            };
            for (size_t i = 0; i < primary_.cells.size() && i < 4; ++i)
                if (auto* knob = dynamic_cast<KnobCell*> (primary_.cells[i].comp))
                {
                    knob->setReadoutBar (true, labels[i]);
                    knob->setUnit (units[i]);

                    //  Only transpose takes an integer interval. Its engine range
                    //  is already -48..48 semitones, so interval 1 is the unit it
                    //  is counted in. tune's range is -1..1 with a x100 display
                    //  multiplier: interval 1 there leaves exactly -1, 0 and 1,
                    //  which is what "up gives 100, down gives -100, nothing in
                    //  between" was. Rounding for display is done in
                    //  formattedReadout(), not by moving the slider's range.
                    if (i == 0)
                        knob->setIntegerStep (true);
                    //  Whole numbers on all four: the engine prints transpose as
                    //  36.00 and phase as 180.0, and none of OCT / SEM / PHS / RND
                    //  has a fraction worth reading. The bubble uses the same
                    //  formatter, so the hover text matches the bar.
                    knob->setReadoutDecimals (0);
                }
            compactRow_ = true;
        }

        //  The wavetable editor has just closed over this column. Whatever it drew
        //  into the table is a frame this column's picture may be caching, and the
        //  table's own version cannot report an in-place edit (see
        //  WaveView::invalidateTablePicture) - so the editor hands the news over
        //  here instead of waiting for a version that is never going to move.
        void invalidateWavetablePicture()
        {
            //  Only the oscillator columns carry one; envelope, LFO and sample
            //  columns have a view but not this one.
            if (waveView_ != nullptr)
                waveView_->invalidateTablePicture();
        }

        void syncFromEngine()
        {
            // A model change rebuilds the rows before anything reads them: the
            // FORMANT group belongs to one filter model, and the strip has to
            // stop offering it the moment the model stops being it (see
            // SecondarySpec's gate). Same sequence as a tab change, because it
            // is the same kind of event - the cells are about to be replaced, so
            // every rectangle publishDests() wrote for this column is about to
            // point at freed memory.
            if (gatesChanged())
            {
                buildRows();
                applyAlpha();
                selectedGroup_ = firstNonEmptyGroup();
                refreshChips();
                buildGroupStrip();
                invalidateDests();
            }

            if (view_ != nullptr)
                view_->syncFromEngine();

            // After the view has synced: frameCount()/currentFrame() are what
            // that call just wrote, so the bar follows the picture by exactly one
            // poll - and a modulator hanging off the frame parameter moves both
            // together, which is the whole point of driving the bar from the
            // driven value rather than from the raw parameter.
            if (frameBar_ != nullptr && waveView_ != nullptr)
            {
                frameBar_->setState (waveView_->frameCount(),
                                     waveView_->currentFrame());

                //  The connections too. Without this the bar's SyncCell hook is
                //  never called, so its connection list stays empty and the
                //  modulation band is never drawn - a drop still landed, it just
                //  had nothing to show for itself.
                frameBar_->syncFromEngine();
                frameBar_->publishRect();
            }

            if (cutoffBar_ != nullptr)
            {
                cutoffBar_->syncFromEngine();
                cutoffBar_->publishRect();
            }

            if (onSwitch_ != nullptr)
            {
                onSwitch_->syncFromEngine();

                //  The strip's colour is this switch's state (see setWholeBar):
                //  one read of the parameter, taken here so a preset load, a
                //  matrix gesture and a click on the plate all land on the same
                //  answer.
                if (nameBar_ != nullptr)
                    nameBar_->setModuleOn (engineRawValue (proc_, onSwitch_->paramName())
                                               >= 0.5f);
            }
            for (auto& c : primary_.cells)
                c.sync->syncFromEngine();
            for (auto& group : secondary_)
                for (auto& c : group.row.cells)
                    c.sync->syncFromEngine();

            // After the cells have synced: the distortion type this reads is one
            // of them, and a sync that ran first would show the slider one poll
            // behind the type that just arrived with the preset.
            syncDistortionPhase();

            const bool on = activeOn();
            if (on != moduleOn_)
            {
                moduleOn_ = on;
                repaint();
            }

            //  Every poll: a cell also goes dead when a sibling moves - the
            //  filter's model under the formant rule - and that is not a module
            //  switch change. setAlpha() early-outs on an unchanged value.
            applyAlpha();
            syncTabState();

            syncInputChips();
            syncStackCount();
            publishDests();
        }

        // Vital fans the stacked waveforms out under the unison chip; the count
        // behind that fan is engine state, so the same poll that reads every
        // other knob reads this one too. Only the unison group has a count, and
        // the read is skipped when the module is off - a disabled oscillator's
        // voice count is not what the chip is showing.
        //
        // Only the plain chip carries a stack count. The tab strip replaced it
        // wherever there is more than one group, and a tab has no room for a
        // number - the count would be sitting on top of the group name it is
        // labelling. The strip's selected tab already says which group you are
        // in, which is the question the count was there to half-answer.
        void syncStackCount()
        {
            if (groupChip_ == nullptr)
                return;

            const std::string name = activePrefix() + "unison_voices";
            int voices = 0;
            if (moduleOn_ && hasEngineControl (proc_, name))
                voices = juce::roundToInt (engineRawValue (proc_, name));

            // Only the unison group has a count to show. Every other group
            // clears it, which is what the chip did for itself when there was a
            // chip per group.
            const bool unison = selectedGroup_ == "UNISON";
            groupChip_->setStack (unison ? voices : 0);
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

        // Double clicking this column's picture. Only an oscillator column has
        // one that means this - see the dynamic_cast in the constructor, which
        // is the same test: a filter curve or a sample waveform has no
        // wavetable to edit. The index is 0-based.
        std::function<void (int)> onWavetableEdit;

        // The wavetable name bar, when this column has one - oscillators only.
        // It is a child of THIS column (see the constructor) so the train can
        // lay it on the name row beside the chip; null everywhere else.
        WavetableBar* nameBar() const { return nameBar_; }

        // The bar is a value member of the WaveView this column owns, so it is
        // destroyed AFTER this column - and a Component's destructor takes
        // itself off its parent. Left attached, that walk would touch a parent
        // that no longer exists. Detaching here, while this object is still
        // whole, is what makes the hand-off safe; the bar then dies with the
        // view that owns it, with no parent to report to.
        ~ModuleColumn() override
        {
            //  removeChildComponent, not Component::removeFromParent: this
            //  JUCE tree has no such member (it was the first thing tried, and
            //  the compiler was right to refuse it).
            if (nameBar_ != nullptr)
                if (auto* host = nameBar_->getParentComponent())
                    host->removeChildComponent (nameBar_);
        }

        void resized() override
        {
            // Vertical stays 1, not kPageEdgeY: this column's height is fixed by
            // the train, so a vertical inset comes straight off the picture - and
            // the picture is the thing this page exists for. The horizontal inset
            // is the one that was reading as "content touching the edge".
            auto r = getLocalBounds().reduced (osui::metrics::kPageEdgeX, 1);

            // The header the train owns: the name strip's line, then the strip
            // that tells you what this column is showing.
            //
            // Both are children of the train or of this column, and the train
            // places them. This reserve is what stops the picture from being
            // drawn *over* them: the picture is laid from the top of the
            // column, so without skipping these two lines the waveform's own
            // furniture sits on top of the strip and the strip disappears -
            // which is exactly what happened when the strips moved up here.
            // The reserve is unconditional, so a column with a single group
            // (no strip) still lines its picture up with its neighbours.
            r.removeFromTop (kTrainHeaderH);

            //  The pitch line, Serum's way: right under the name, above the
            //  picture. It used to be the 49px dial row at the very bottom -
            //  the row that hung off the page edge on this column - so moving
            //  it up here is what gives the picture its height back AND removes
            //  the clipping, in one move.
            //
            //  Reserved on EVERY column, filled on the oscillators only. The
            //  filter keeps no readout bars - its five dials want the travel a
            //  bar cannot give - but if it skipped the stripe its picture would
            //  start 28px higher and every row under it would sit 28px off the
            //  grid the four columns are supposed to share. Same rule the group
            //  strip and the name row already follow.
            {
                auto compact = r.removeFromTop (kCompactH);
                if (nameBarInStripe_ && nameBar_ != nullptr)
                {
                    //  The filter's model strip takes this row (see the
                    //  FilterResponseView branch in the constructor). 1px top
                    //  and bottom keeps it off the row's edges, the way the
                    //  readout capsules below keep their own inset.
                    nameBar_->setBounds (compact.reduced (0, 1));
                }
                else if (compactRow_ && ! primary_.cells.empty())
                {
                    //  Quarter of a column each. 60px holds a three-letter label
                    //  and a value; the two that need it keep the wider half only
                    //  when there are two, so this divides by what is there.
                    const int n = (int) primary_.cells.size();
                    //  Exact quarters, with the rounding remainder folded into
                    //  the last cell. Integer division used to drop it outside
                    //  the stripe: the four capsules agreed in width, but the
                    //  last one stopped 1-2px short of the content edge, which
                    //  at 150% reads as a row that does not end where the
                    //  picture above it ends.
                    const int total = compact.getWidth();
                    int left = 0;
                    for (int i = 0; i < n; ++i)
                    {
                        const int next = juce::roundToInt ((double) total * (double) (i + 1)
                                                           / (double) n);
                        primary_.cells[(size_t) i].comp->setBounds (
                            juce::Rectangle<int> (compact.getX() + left, compact.getY(),
                                                  next - left, compact.getHeight())
                                .reduced (1, 0));
                        left = next;
                    }
                }
                r.removeFromTop (kTrainGap);
            }

            // The picture is placed first, from the top, at a capped height.
            //
            // It used to be placed last and take every pixel left over, which is
            // what made it a 1:1.2 slab taller than the three rows under it put
            // together. A wavetable is read for its shape, and a wide flat
            // rectangle is a better home for a wave than a tall one is: the
            // picture's own furniture is a strip of bar and caption across the
            // top, so a taller box is a taller box of empty air around the wave.
            //
            // It is also what sets the column's height. Everything below this is
            // a fixed number of rows, so the picture is the only part that can
            // flex, and capping it is what stops a column from being as tall as
            // whatever page it was handed. kPictureMaxH is that cap.
            //
            // Placing it first also means the rows below stack straight onto its
            // bottom edge, and the spare room ends up under the last row, where
            // an empty strip reads as margin rather than as a hole in the middle
            // of the column.
            //
            // The frame bar is not placed here: it takes the strip band below,
            // with the filter's routing chips, so an oscillator's frame axis and
            // the filter's OSC1..SMP share one line (see kTrainChipH).
            // Everything under the picture is a fixed stack of rows, so the
            // picture is the only part that can flex - and the part that pays
            // when one of them grows. The secondary row did grow, to give its
            // dials the room a modulation collar needs (see kTrainSecondaryH),
            // and the page did not grow with it. The cap is therefore computed
            // from what the stack below actually asks for rather than being a
            // flat constant, which keeps the trade to the columns that have the
            // row: a column without one still caps at kPictureMaxH and its
            // picture does not move at all.
            //
            // Asked for here, before the picture, because the answer is what
            // sets the cap. Neither answer depends on the layout: the group and
            // the column's width are both settled before anything is placed,
            // and removeFromTop only ever takes height, never width.
            auto& group = currentGroup();
            auto* groupSpec = currentGroupSpec();
            const int wantedColumns = groupSpec != nullptr ? groupSpec->columns : 0;
            //  Two rows on every column, and both of them are used:
            //
            //  - an oscillator: the selected group alone (TONE 6 -> 3+3,
            //    SHAPE 5 -> 3+2), three columns;
            //  - the filter: its own five dials plus the selected group's three,
            //    one grid of eight across four columns = 4+4. Its first row used
            //    to be laid out above, on the stripe; the filter has no stripe,
            //    so that row is here instead - and eight is exactly four by two.
            const int secondaryRows = juce::jmax (2, rowsNeeded (group, r.getWidth(),
                                                                wantedColumns));

            if (view_ != nullptr)
            {
                // The secondary row grew (kTrainSecondaryH) so its dials could
                // carry a modulation collar. The page did not grow with it and
                // the rest of the stack is fixed, so the picture is what pays.
                //
                // Paying out of the cap rather than out of the column's spare
                // room is the whole point: the group row then moves up by the 8
                // the picture gave back while its own bottom edge stays put, and
                // the primary row below it does not move at all. Spending the
                // spare room instead would have pushed the primary row 2px down
                // - small, but it would have moved a row that was already right,
                // on columns that were already working. A column with no
                // secondary row is not touched: its cap is still kPictureMaxH.
                //
                // Clamped at zero because the row is 34 now, below the 38 the
                // cap was measured against. "How much taller than the baseline
                // this row is" is a question with no negative answer - a row that
                // shrank owes the picture nothing, and without the clamp the
                // subtraction would hand the picture +4 and quietly make every
                // wave box in the train taller than the ceiling that was chosen
                // for it.
                const int paid = 0;
                const int pictureH = juce::jmin (r.getHeight(), kPictureMaxH - paid);

                // Below this the picture is a sliver; hide it and spend the room
                // on the rows instead.
                view_->setVisible (pictureH >= 56);
                if (pictureH >= 56)
                {
                    view_->setBounds (r.removeFromTop (pictureH));
                    r.removeFromTop (kTrainGap);
                }
            }

            // The strip band: one row every column reserves, claimed by
            // exactly one thing per column.
            //
            // It used to be the filter's alone, and privately: its OSC1..SMP sat
            // on a 16px row of their own with a 3px gap above, and those 19px put
            // every row under them - the TYPE | FORMANT strip and both knob rows
            // - out of step with the oscillators'. Two halves of one train, out
            // of step by a fifth of a row. Raising the routing chips into this
            // band (which every column already reserved anyway) put the four
            // columns' rows back on one grid; kTrainChipH is that band, a slot
            // the bottom of which holds the bar and the chips (see kFrameBarH).
            //
            // What claims it depends on the column, never both:
            //   - an oscillator spends it on its frame bar - the wavetable frame
            //     axis, which belongs on the same line as the routing chips it
            //     answers to;
            //   - the filter spends it on its OSC1..SMP routing chips, with a
            //     plain group chip sharing the line when the column has one;
            //   - a column with neither (the oscillators' second axis is a tab
            //     strip, which lives in the name row) leaves it blank.
            // The band is reserved exactly once on every column, which is what
            // keeps the group strip and the knob rows below at the same y across
            // all four.
            auto chips = r.removeFromTop (kTrainChipH);

            if (frameBar_ != nullptr)
            {
                // The bar takes the band's *bottom*, with a hairline under it.
                // Centring it in a 16px band would float it - the frame axis of
                // a wavetable sits on the picture's floor, and the floor is the
                // band's bottom edge. Two pixels of pad keep it from welding to
                // the row below, which the chips on the filter column do not
                // need (they are pills, and read apart from that row by their
                // own outline). The rest of the band above the bar is blank by
                // design: an oscillator with a picture always has its second
                // axis as a tab strip, which lives in the name row, so there is
                // no plain chip competing for these pixels. The guard is what
                // makes that safe rather than merely true today.
                auto bar = chips;
                bar.removeFromBottom (kFrameBarGap);
                frameBar_->setBounds (bar.removeFromBottom (kFrameBarH));
            }
            else if (cutoffBar_ != nullptr)
            {
                //  The filter's band: the cutoff bar takes it, on the same line
                //  and with the same geometry as an oscillator's frame bar, so
                //  the two columns' bars are one horizontal band across the
                //  train.
                auto bar = chips;
                bar.removeFromBottom (kFrameBarGap);
                cutoffBar_->setBounds (bar.removeFromBottom (kFrameBarH));
            }
            else if (groupTabs_ == nullptr && groupChip_ != nullptr)
            {
                // The band is otherwise the plain chip's row, exactly as it was.
                // A column whose second axis is a tab strip has no plain chip -
                // the strip takes the name row - and lays nothing here, but the
                // band stays reserved so the grid holds.
                //
                // The filter's routing chips are NOT here: they moved down to
                // the group row (see layoutInputChips), because this band is now
                // where its CUTOFF bar goes.
                layoutChips (chips);
            }

            // The group strip, on the row directly under the picture.
            //
            // Every column with a second axis draws it here: an oscillator's
            // WAVETABLE | UNISON | MORPH and the filter's TYPE | FORMANT are the
            // same kind of thing - the second question the picture raises - and
            // they belong on the same line, under the picture, so the four
            // columns read as one grid. They used to live in the header, one
            // line under the name, which is what made a column's picture start
            // lower whenever it had one and left the two halves of the train
            // visibly out of step.
            //
            // The row is reserved for *every* column, shown or not: a column
            // with a single group has no strip and would otherwise hang its
            // knobs one row higher than its neighbours', and the four columns
            // would stop reading as one grid. A blank row on the left, a strip
            // on the right, everything below still level.
            r.removeFromTop (kTrainGap);
            auto groupRow = r.removeFromTop (kTrainGroupH);
            if (! inputChips_.isEmpty())
            {
                // The filter's routing chips take this row instead of its group
                // strip - the strip (TYPE|FORMANT) is gone, and what chooses
                // between the two groups is now a switch in the dial grid.
                layoutInputChips (groupRow);
            }
            else if (auto* gs = externalGroupStrip())
            {
                gs->setBounds (groupRow);
            }

            // `group`, `groupSpec`, `wantedColumns` and `secondaryRows` were
            // settled at the top of this function: they are the same stack the
            // picture's cap is computed from, so they have to be asked for
            // before it is placed.
            //  No primary row down here any more: it is the compact stripe under
            //  the name (see the top of this function). What is left at the
            //  bottom is the selected group's dial row and nothing else, which is
            //  also why this column no longer hangs off the page edge.
            if (secondaryRows > 0)
                r.removeFromTop (kTrainGap);
            auto secondary = r.removeFromTop (secondaryRows * kTrainSecondaryH);

            if (secondaryRows > 0)
            {
                bool hasRail = false;
                for (const auto& c : group.cells)
                    if (dynamic_cast<PhaseStrip*> (c.comp) != nullptr)
                        hasRail = true;

                if (compactRow_ && hasRail)
                {
                    //  SHAPE: MORPH on the left, DIST on the right, and the
                    //  distortion's phase as a 20px rail between them. The rail
                    //  takes its width out of both dial columns rather than
                    //  sitting in a column of its own, so the two dials stay the
                    //  same size as each other and the pair still reads as a
                    //  pair. It spans both rows, which is why it is placed here
                    //  and not by layoutRow.
                    constexpr int kRailW = 20;
                    auto left  = secondary.removeFromLeft ((secondary.getWidth() - kRailW) / 2);
                    auto rail  = secondary.removeFromLeft (kRailW);
                    auto right = secondary;

                    auto place = [&group] (const char* suffix, juce::Rectangle<int> box)
                    {
                        for (auto& c : group.cells)
                            if (juce::String (c.name).endsWith (suffix))
                            {
                                c.comp->setBounds (box);
                                return;
                            }
                    };

                    place ("spectral_morph_amount", left.removeFromTop (kTrainSecondaryH));
                    place ("spectral_morph_type",   left);
                    place ("distortion_amount",     right.removeFromTop (kTrainSecondaryH));
                    place ("distortion_type",       right);
                    place ("distortion_phase",      rail);
                }
                else if (compactRow_)
                {
                    //  TONE is 6 (3+3). PAN and LEVEL are in its own list now, so
                    //  the group lays out as it comes.
                    layoutRow (group, secondary, kTrainSecondaryH, 3);
                }
                else if (cutoffBar_ != nullptr)
                {
                    //  The filter's grid: six slots, three across and two down.
                    //  Five dials and the FORMANT switch, and the switch is
                    //  pinned to slot 1 - the second cell of the top row. The
                    //  five dials therefore sit in the same five slots on both
                    //  pages, so flipping the switch swaps what is written on
                    //  them rather than re-laying the row out.
                    //
                    //  Three columns, not four: it is the count the oscillators
                    //  use, and it is what makes a filter dial the same width as
                    //  an oscillator dial (88px here, 66 at four). The row is
                    //  laid out by slot rather than by cell index because of the
                    //  hole; layoutRow cannot express that.
                    //  Two shapes, and the model decides between them: six dials
                    //  (no formant branch, CUTOFF in slot 1) or five dials plus
                    //  the switch (slot 1 taken, CUTOFF absent from this page).
                    const bool onFormantPage = formantPage_;
                    layoutFlipGrid (onFormantPage ? group : primary_,
                                    secondary, kTrainSecondaryH,
                                    /*slot1IsDial=*/ ! onFormantPage && ! formantOffered_,
                                    /*skipCell=*/ (onFormantPage || ! formantOffered_)
                                                      ? -1 : (int) cutoffCell_);
                }
                else
                {
                    //  Any other column without a stripe: its own row plus the
                    //  selected group's, in one grid. The filter used to come
                    //  through here too (five dials + three group cells across
                    //  four columns, 4+4); it has its own slot grid now, one
                    //  branch up, because of the hole the switch sits in.
                    Row both;
                    both.cells = primary_.cells;
                    for (const auto& c : group.cells)
                        both.cells.push_back (c);
                    layoutRow (both, secondary, kTrainSecondaryH, 4);
                }
            }

            // Vital brackets an oscillator's TRANSPOSE and TUNE under one
            // "PITCH" frame, which is how its pitch control reads as a single
            // thing at a glance rather than as two knobs that happen to sit
            // next to each other. The same two parameters open our primary row,
            // so the same bracket goes around them - measured here, after the
            // row has been laid out, because only then are the two rectangles
            // real. Read by paint(); nothing else depends on it.
            //  The PITCH bracket is gone. It existed because TRANSPOSE and TUNE
            //  sat in a dial row with no other sign of belonging together; on the
            //  compact stripe the two bars are the first two of four and are
            //  labelled OCT and SEM, which is Serum's own reading of the same
            //  pair. pitchGroup_ stays as an empty rectangle because paint() asks
            //  it whether there is anything to draw.
            pitchGroup_ = {};

            // Only the selected group's cells are on screen. Every group was
            // built with its own cells, and laying out one group does not move
            // the others - so a group that shares a row position with the
            // selected one stayed visible underneath it. Two groups, two sets
            // of knobs stacked on the same pixels, and the one on top was
            // whatever happened to be added last.
            //
            //  On the filter the group's cells are not a row under the dials,
            //  they are the same six slots, so they are only on screen while
            //  the FORMANT switch is on the formant page. `selectedGroup_` says
            //  which group the column would edit; `formantPage_` says whether
            //  it is the one being shown, and the two are not the same question
            //  here.
            const bool groupOnScreen = cutoffBar_ == nullptr || formantPage_;
            for (auto& candidate : secondary_)
            {
                const bool isCurrent = groupOnScreen && groupSpec != nullptr
                                        && &candidate == groupSpec;
                for (auto& c : candidate.row.cells)
                {
                    c.comp->setVisible (isCurrent && cellShown (c));

                    //  The phase rail is lit by the distortion's type, not by
                    //  whether it has one of its own: an inert rail that is still
                    //  in its place says "nothing to adjust here", which is what
                    //  a None type means.
                    if (auto* strip = dynamic_cast<PhaseStrip*> (c.comp))
                    {
                        constexpr size_t kSuffix = 16;   // "distortion_phase"
                        const std::string prefix = c.name.substr (0, c.name.size() - kSuffix);
                        const int type = juce::roundToInt (
                            engineRawValue (proc_, prefix + "distortion_type"));
                        //  Anything but None. The type is a 13-value enum
                        //  (None + twelve shapes) and the old bound of 6 here
                        //  and in cellShown was counting only the first seven -
                        //  choosing FM <- Osc (7) or anything after it left the
                        //  phase control dead, which is exactly what it looked
                        //  like on screen.
                        strip->setActive (isCurrent && type >= 1);
                    }
                }
            }

            //  The filter's own row shows only while the switch is off it, and
            //  its cutoff dial also stands down while the switch is holding
            //  slot 1. Every other column's primary row is either the compact
            //  stripe (oscillators) or nothing, so this is the filter's alone.
            if (cutoffBar_ != nullptr)
                for (size_t i = 0; i < primary_.cells.size(); ++i)
                    primary_.cells[i].comp->setVisible (
                        ! formantPage_ && ! (i == cutoffCell_ && formantOffered_));
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            auto full = getLocalBounds().toFloat().reduced (0.5f);

            if (neu::on())
            {
                // A module is a card standing out of the page, and whether it is
                // switched on is exactly the difference between a card and a
                // panel: off is pressed into the surface, on is lifted off it.
                //
                // That replaces the accent outline this used to carry, and it is
                // not a loss of information - the outline was the module's colour
                // at 0.35 or 0.12 alpha, i.e. the same hue with the same meaning
                // ("how this module is doing") said twice, by a border *and* by
                // the column's own lamp. The style has no borders at all, so the
                // one that was carrying state has to become a shape instead.
                //  One Card role for both lighting states: "lifted off the
                //  surface" and "pressed into it" are the same shape, and two
                //  literals here were two chances for them to disagree.
                if (moduleOn_)
                    neu::raised (g, full, osui::shapes::r_card, osui::kWidgetBg, 0.85f,
                                 neu::Corner::Card);
                else
                    neu::inset (g, full, osui::shapes::r_card, osui::kWidgetBg, 0.55f,
                                neu::Corner::Card);

                paintPitchBracket (g);
                return;
            }

            //  The fill and the stroke are the same outline drawn twice, so they
            //  read the role once. Two literals here means the stroke drifts off
            //  the fill's corner as soon as the skin or the role changes.
            const float rCard = osui::shapes::radius (neu::Corner::Card, full,
                                                      osui::shapes::r_card);

            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (full, rCard);
            g.setColour (accent_.base.withAlpha (moduleOn_ ? 0.35f : 0.12f));
            g.drawRoundedRectangle (full, rCard, 1.0f);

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

            g.setFont (osui::uifont::font (osui::metrics::kFontTiny, true));
            g.drawText (kBracketCaption, line, juce::Justification::centred, false);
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
                if (group.title == selectedGroup_)
                    dump (group.row);
            // The group chip is the only aiming source left in that row, and it
            // now says which group it is showing rather than which group it is -
            // a test that clicks it has to know both that it is there and what
            // the menu behind it will be about.
            if (groupChip_ != nullptr)
                moddrag::trace ("groupchip  " + selectedGroup_
                                + "  groups " + juce::String (secondary_.size())
                                + "  screen " + groupChip_->getScreenBounds().toString());
            else if (groupTabs_ != nullptr)
                // The multi-group columns carry the same two facts on the strip
                // that replaced the chip, and for the same reason: a test that
                // aims at a segment has to know where the segments are, and one
                // that asks "is this column still offering that group" has to be
                // able to read the count rather than infer it from a missing
                // line. The fields are in `groupchip`'s order on purpose - two
                // tags, one shape, so a reader can parse both with one pattern.
                moddrag::trace ("groupstrip  " + selectedGroup_
                                + "  groups " + juce::String (secondary_.size())
                                + "  screen " + groupTabs_->getScreenBounds().toString());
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

        // This column draws no chip in the name row. The row is still skipped
        // (see resized()), so hiding it moves nothing - the FILTER column's
        // tab strip is the only thing naming it, and two labels for one column
        // is one too many. See ColumnSpec::hideName.
        bool hidesName() const { return spec_.hideName; }

        // The strip this column puts in the NAME row, or null if the name row
        // is not where its strip goes.
        //
        // This is the filter's FILTER 1 | FILTER 2 pair. Those two pills answer
        // the same question the "OSC 1" chip does next door - which instance of
        // this column am I looking at - so they belong on the same line as it,
        // not on a line of their own under it. Putting them here also means the
        // filter's picture starts at the same y as the oscillators': the name row
        // is a row every column already pays for, so a strip that lives in it
        // costs no extra height.
        //
        // Keyed off hidesName for now because the filter is the only column with
        // a paired strip *and* no name chip. A column that wanted both a name
        // chip and a strip on that row would need a second flag, not this one.
        train::PairTabs* nameRowStrip()
        {
            return (hidesName() && paired_) ? tabs_.get() : nullptr;
        }

        // The group selector, when the column has more than one group.
        //
        // The train used to lay this out inside the column, one row under the
        // name strip, and that is what put the four columns out of step: the
        // picture is placed from the top, so any header furniture a column
        // carries is height the others do not pay, and FILTER - the one column
        // with a second strip - drew its waveform 25px lower than the three
        // oscillators. The train lays the strip out now, and it lays it out
        // *under the picture* (see externalGroupStrip) rather than in the
        // header, so every column's header is the name row and nothing more.
        //
        // Null for a column whose strip has been handed off to the group row, so
        // the train does not put it up here as well.
        train::PairTabs* headerStrip()
        {
            if (nameRowStrip() != nullptr)
                return nullptr;
            if (groupTabs_ != nullptr && groupTabs_->groupsAreExternal())
                return nullptr;
            return paired_ ? tabs_.get() : groupTabs_.get();
        }

        // The group strip that lives under the picture rather than in the
        // header, or null when this column has none.
        //
        // Every column with a second axis has one now: an oscillator's
        // WAVETABLE | UNISON | MORPH and the filter's TYPE | FORMANT are the
        // same kind of thing - the second question the picture raises - and they
        // are drawn on the same row under it, so the four columns read as one
        // grid instead of two designs stacked.
        //
        // Keyed off the strip's own flag rather than off the column's shape: the
        // flag is what setGroupsExternal() sets, and it is the strip that knows
        // whether it was handed off.
        train::PairTabs* externalGroupStrip()
        {
            return (groupTabs_ != nullptr && groupTabs_->groupsAreExternal())
                       ? groupTabs_.get() : nullptr;
        }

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
            gateSeen_.clear();

            const std::string prefix = activePrefix();
            onSwitch_.reset();
            if (hasEngineControl (proc_, prefix + "on"))
                onSwitch_ = std::make_unique<ControlSwitch> (proc_, prefix + "on", accent_.base);

            buildRow (withPrefix (prefix, spec_.primary), primary_);

            //  Which primary cell is CUTOFF. It owns slot 1 and steps aside for
            //  the FORMANT switch, so both the layout and the visibility pass
            //  have to name it rather than count to one - the spec is a list and
            //  this is the only place that knows what is in it.
            cutoffCell_ = (size_t) -1;
            for (size_t i = 0; i < primary_.cells.size(); ++i)
                if (juce::String (primary_.cells[i].name).endsWith ("_cutoff"))
                    cutoffCell_ = i;

            for (const auto& group : spec_.secondary)
            {
                // A gated group is built only while its control says so. The
                // value is remembered here - in spec order, one entry per gated
                // group - so the poll can tell a model change from an ordinary
                // frame; recording it at the same moment it is tested is what
                // keeps the two from disagreeing about how many gates there are.
                if (! group.gateParam.empty())
                {
                    // The gate keeps its own observable, told the same way the
                    // chip and the strip are: `value` is what the control says
                    // now, `offered` is whether that keeps the group. A count on
                    // its own cannot separate a gate that said no from a row
                    // that never got built, and those are two different bugs -
                    // this line is what told them apart when the strip was first
                    // wired (the gate was right; the strip was simply never
                    // rebuilt, and the count alone read as "the gate is broken").
                    const int now = readGate (group);
                    moddrag::trace ("gate  " + juce::String (prefix + group.gateParam)
                                    + "  value " + juce::String (now)
                                    + "  offered " + juce::String (gateOffered (group.gateValues, now) ? 1 : 0));
                    gateSeen_.push_back (now);
                    if (! gateOffered (group.gateValues, now))
                        continue;
                }

                secondary_.push_back (Group { group.title, Row(), group.columns });
                buildRow (withPrefix (prefix, group.params), secondary_.back().row);
            }

            //  Does this column's dial grid have a second page at all? Only the
            //  filter builds one, and only for the one model that reads those
            //  five - so the answer is "some gated group survived its gate".
            //  When it did not, the switch is taken off screen and the page is
            //  closed: leaving it on the formant five would show five dials for
            //  a model that no longer reads them, which is the exact lie the
            //  gate exists to prevent.
            syncFormantFlip();
        }

        //  Puts the FORMANT switch in step with the rows that were just built.
        //  Called from buildRows (the rows are what the answer is about) and
        //  once from the constructor, where the switch is created after the
        //  first buildRows has already run.
        void syncFormantFlip()
        {
            if (formantFlip_ == nullptr)
                return;
            formantOffered_ = ! secondary_.empty();
            if (! formantOffered_)
                formantPage_ = false;
            formantFlip_->setOn (formantPage_);
            formantFlip_->setVisible (formantOffered_);
        }

        // The value a gate test is about: the named control, with whatever
        // prefix the active tab or enable parameter gives this column right now.
        int readGate (const SecondarySpec& group) const
        {
            return juce::roundToInt (engineRawValue (proc_, activePrefix() + group.gateParam));
        }

        static bool gateOffered (const std::vector<int>& allowed, int value)
        {
            for (int v : allowed)
                if (v == value)
                    return true;
            return false;
        }

        // True when a gated group's control has moved since the rows were built,
        // i.e. when the chip strip and the row under it are now describing a
        // model that is no longer in force. Cheaper than it looks: one control
        // read per gated group per poll, and the instrument has one such group.
        bool gatesChanged() const
        {
            int i = 0;
            for (const auto& group : spec_.secondary)
            {
                if (group.gateParam.empty())
                    continue;
                if (i >= (int) gateSeen_.size() || gateSeen_[(size_t) i] != readGate (group))
                    return true;
                ++i;
            }
            return false;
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
            // The rows were just rebuilt, so every rectangle publishDests()
            // wrote for this column belongs to a component that no longer
            // exists. Letting a reader keep those is the same stale-geometry
            // bug selectGroup() invalidates for, only worse: here they point at
            // freed memory rather than at the wrong parameter.
            invalidateDests();
            syncTabState();
            if (view_ != nullptr)
                if (auto* fr = dynamic_cast<FilterResponseView*> (view_.get()))
                    fr->setActiveFilter (activeTab_ + 1);

            //  CUTOFF is a column-level bar, not a cell in the rebuilt grid, so
            //  it has to be pointed at the new tab's parameter by hand.
            if (cutoffBar_ != nullptr)
                cutoffBar_->setParam (activePrefix() + "cutoff");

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

                // `*_transpose_quantize` is a 13-bit semitone mask with no label
                // table, so the two rules below both decline it and it would be
                // built as a knob reading 0..8191 - a shape that cannot say
                // which notes are snapped. It gets the keyboard cell instead.
                // Matched by suffix rather than by name so the sample module's
                // twin is covered by the same branch.
                if (juce::String (name).endsWith ("transpose_quantize"))
                {
                    auto* c = new QuantizeCell (proc_, name, accent_.base);
                    cell.comp = c;
                    cell.sync = c;
                    cells_.add (c);
                }
                //  The distortion's phase is a rail between two dials, not a
                //  third dial (see PhaseStrip): it only applies once a type is
                //  chosen, so it is drawn as a modifier of the distortion side.
                else if (juce::String (name).endsWith ("distortion_phase"))
                {
                    auto* c = new PhaseStrip (proc_, name, accent_.base);
                    cell.comp = c;
                    cell.sync = c;
                    cells_.add (c);
                }
                else if (isSwitch (*d))
                {
                    auto* c = new SwitchCell (proc_, name, accent_.base);
                    cell.comp = c;
                    cell.sync = c;
                    cells_.add (c);
                }
                else if (isChoice (*d))
                {
                    auto* c = new ChoiceCell (proc_, name, accent_.base);

                    //  On SHAPE each dropdown sits directly under the dial it
                    //  modifies, and that dial's caption already names the pair -
                    //  so the box carries no caption and takes the cell instead.
                    //  Same suffix match as everywhere else here: fully qualified
                    //  names only, so the filter's own `_type` is untouched.
                    if (juce::String (name).endsWith ("spectral_morph_type")
                        || juce::String (name).endsWith ("distortion_type"))
                        c->setCaptionless (true);

                    cell.comp = c;
                    cell.sync = c;
                    cells_.add (c);
                }
                else
                {
                    auto* c = new KnobCell (proc_, name, accent_.base, accent_.tip);

                    //  SHAPE's two dials drop the "AMT" the abbreviation table
                    //  adds. On that page each dial sits directly above its own
                    //  dropdown, so "SPEC MORPH AMT" over "None" was the same
                    //  word twice; SPEC MORPH and DIST are enough to tell the
                    //  two columns apart.
                    if (juce::String (name).endsWith ("spectral_morph_amount"))
                        c->setCaptionText ("SPEC MORPH");
                    else if (juce::String (name).endsWith ("distortion_amount"))
                        c->setCaptionText ("DIST");

                    // The train was the first place the value stopped being
                    // resident: a cell here is 34px (kTrainPrimaryH) and has no
                    // room for a box under the dial, so the number moves into the
                    // bubble that appears while the control is hovered or held.
                    //
                    // Set at each call site rather than inside KnobCell because
                    // the cell type is used on three pages and each gave its box
                    // up for a different reason: the train for height, the dock
                    // and the pages so that every parameter with a control has a
                    // reading, and the pedal band because the box was spending
                    // the dial's room (see FxPedals.h buildCell). Nothing keeps a
                    // standing readout any more - the dock's compact tier still
                    // hides its box under a separate flag, because its cells are
                    // too small to hold one rather than because the number moved.
                    c->setFloatingReadout (true);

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
            // Both shapes are rebuilt from scratch here; this runs again when a
            // merged column switches tabs and the rows are named after the tab
            // (selectTab -> buildRows -> refreshChips). Resetting both first
            // means the unique_ptr that is about to be unused does not survive
            // as a second live selector parented to this column.
            groupChip_.reset();
            groupTabs_.reset();

            if (paired_)
            {
                // A merged column's strips are split in two now: the module tabs
                // (FILTER 1 | FILTER 2) go up into the name row, and the groups
                // (TYPE | FORMANT) go down onto the group row under the picture.
                //
                // They used to be one strip with the group line inside the pills,
                // which is what made the pills two lines tall and put them under
                // the name instead of beside their neighbours' names. Splitting
                // them is what lets the pills sit in the name row: a pill there
                // is one line, and the group row waits for them below.
                //
                // The tab pair carries no group line at all: setGroups with an
                // empty list is exactly the plain pair of pills that
                // preferredHeight/tabRects already draw for a strip with no
                // second line. It is NOT setGroupsExternal - that would make
                // this strip draw the groups as its own content, and the groups
                // are not what belongs in the name row.
                tabs_->setGroups (juce::StringArray());
                tabs_->setActiveGroup (selectedIndex());

                if (secondary_.size() > 1)
                {
                    juce::StringArray labels;
                    for (const auto& group : secondary_)
                        labels.add (group.title);

                    // The labels go in through setGroups, NOT the constructor:
                    // the constructor fills the *tab* list and leaves groups_
                    // empty, so passing them there and only calling
                    // setGroupsExternal left the strip with no labels at all -
                    // it painted its track and no text. setGroups puts them in
                    // groups_, which is the list paintGroups()/hitGroup() read.
                    groupTabs_ = std::make_unique<train::PairTabs> (accent_.base,
                                                                    juce::StringArray());
                    groupTabs_->setGroups (labels);
                    groupTabs_->setDotsVisible (false);
                    // Groups-as-content: the labels ARE this strip. Wired
                    // through onSelectGroup (not onSelect) so it takes the same
                    // hit path a strip's own group line does.
                    groupTabs_->setGroupsExternal (true);
                    groupTabs_->onSelectGroup = [this] (int i) { selectGroup (i); };
                    groupTabs_->setActive (selectedIndex());
                    addAndMakeVisible (*groupTabs_);
                }
                resized();
                return;
            }

            // A standalone column's group strip, on the group row under the
            // picture - the same row the filter puts its TYPE | FORMANT on, and
            // the same row every other column reserves and leaves empty.
            //
            // It used to ride in the header, one line under the name, and the
            // choice there was a single chip that opened a popup menu. The menu
            // was the whole problem: which group you are in is the first thing
            // the column should say, and a menu hides it behind a click and then
            // shows the choices in a floating box that covers the picture you
            // are looking at. Vital draws the same choice as the row of tabs it
            // is - several names, one of them lit - and so does this, one row
            // lower, where the picture's own caption used to be.
            //
            // Drawn as the same segmented track the filter uses (paintGroups),
            // not as a row of separate pills.
            //
            // A row of own-width pills was tried here and it was wrong twice
            // over: the three labels are wide enough that a measured row either
            // clipped ("WAVET...", "UNI...", "MO...") or ran off the column, and
            // the track style is what this row already spoke before the move.
            // WAVETABLE | UNISON | MORPH and TYPE | FORMANT are the same kind of
            // thing - the second question the picture raises, answered on one
            // line under it - so they are drawn the same way. An equal segment
            // per name cannot clip: the row is divided, not the names measured.
            //
            // A column with a single group gets no strip at all: one tab is a
            // label with the affordance of a button and nothing behind it, and
            // every column without a second group would wear one. The row is
            // still reserved for it (resized() reserves it unconditionally), so
            // its knobs stay level with its neighbours'.
            buildGroupStrip();

            // The row *observes* whichever strip was built; the unique_ptr above
            // owns it. This used to be chips_.add (groupChip_.get()) on an
            // OwnedArray, which made two owners of one object: members are
            // destroyed in reverse declaration order and groupChip_ is declared
            // after chips_, so the unique_ptr freed the chip first and the array
            // was then left holding a dangling pointer - and deleting it a
            // second time is what crashed FL on every minimise: the array's
            // destructor walked its elements, dereferenced the freed chip's
            // vtable pointer, and read from null (ErraSynth.dll+0x1CDD4E).
            //
            // A plain pointer list keeps the row enumerable for layout and
            // tracing without claiming ownership, so there is exactly one owner
            // and the order stops mattering.
            //
            // A handed-off group strip is NOT a header chip: resized() lays it
            // out on the group row, so putting it in chips_ would have
            // layoutChips() draw it up in the header as well. Every multi-group
            // column's strip is handed off now, so what is left for this list is
            // the filter's name-row pills - which the page places, not this list
            // - and the single-group columns' plain chip.
        }

        // Builds the group strip: the segmented track for a column with more
        // than one group, the plain chip for a column with exactly one. Called
        // from the constructor and again whenever the *gate* changes how many
        // groups there are - a strip built for two and left standing when the
        // filter model takes the second one away is a control offering a group
        // that is no longer there, and the chip that replaces it only appears if
        // somebody rebuilds it.
        //
        // Both pointers are cleared first: as the count crosses 1 the owning one
        // changes, and a leftover of the other kind would keep drawing over the
        // new one.
        void buildGroupStrip()
        {
            // The pointer list is non-owning (see the note it carries about the
            // FL minimise crash), so the old entries have to be taken out before
            // the objects they point at go away.
            for (auto* p : { (juce::Component*) groupTabs_.get(), (juce::Component*) groupChip_.get() })
                for (int i = (int) chips_.size(); --i >= 0;)
                    if (chips_.getUnchecked (i) == p)
                        chips_.remove (i);

            groupTabs_.reset();
            groupChip_.reset();

            //  A column whose group row is spent on its routing chips has no
            //  room for a group chip, and no use for one: the filter's second
            //  page is the FORMANT switch in its dial grid, so a chip up here
            //  reading "FORMANT" would be a third label for a choice that is
            //  already made twice (the model strip above says the model, the
            //  switch says which page) - and it would take 60px out of the four
            //  routing chips to say it.
            if (! inputChips_.isEmpty())
                return;

            if (secondary_.size() > 1)
            {
                juce::StringArray labels;
                for (const auto& group : secondary_)
                    labels.add (group.title);

                groupTabs_ = std::make_unique<train::PairTabs> (accent_.base,
                                                                juce::StringArray());
                groupTabs_->setGroups (labels);
                groupTabs_->setDotsVisible (false);
                groupTabs_->setGroupsExternal (true);
                groupTabs_->onSelectGroup = [this] (int i) { selectGroup (i); };
                groupTabs_->setActive (selectedIndex());
                addAndMakeVisible (*groupTabs_);
            }
            else
            {
                groupChip_ = std::make_unique<train::Chip> (groupChipName(), accent_.base);
                groupChip_->setSelected (true);
                addAndMakeVisible (*groupChip_);
            }

            if (groupTabs_ != nullptr && ! groupTabs_->groupsAreExternal())
                chips_.add (groupTabs_.get());
            else if (groupTabs_ == nullptr && groupChip_ != nullptr)
                chips_.add (groupChip_.get());

            resized();
        }

        // Move the column onto another group of parameters. The rows are
        // rebuilt by the same path the engine poll takes, so the strip only has
        // to record the pick and ask for a re-layout.
        void selectGroup (int index)
        {
            if (index < 0 || index >= (int) secondary_.size())
                return;
            selectedGroup_ = secondary_[(size_t) index].title;
            // Whichever strip is carrying the choice: every column with a
            // second axis carries it on the group strip under the picture
            // (externalGroupStrip), a column that still has one in the header
            // gets that, and a single-group column's plain chip just shows the
            // name.
            if (auto* gs = externalGroupStrip())
                gs->setActive (index);
            else if (auto* strip = headerStrip())
                strip->setActiveGroup (index);
            else if (groupChip_ != nullptr)
                groupChip_->setSelected (true);
            invalidateDests();
            resized();
        }

        // What the plain chip says: the current group's name. Only a column
        // with a single group builds one now - everything with a choice draws
        // the tab strip instead - so there is no chevron: the chip is a label,
        // and a click on it does nothing because there is nowhere to go.
        juce::String groupChipName() const
        {
            return selectedGroup_.isEmpty() ? juce::String() : selectedGroup_;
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

        //  The filter's dial area, as six fixed slots (3 x 2). Slot 1 - the
        //  second cell of the top row, the one an oscillator puts QUANT in - is
        //  either the FORMANT switch or the cutoff dial, never a hole.
        //
        //  A slot grid rather than layoutRow because slot 1 is not always a
        //  cell: the switch has no parameter, so no Cell, so the row's cell
        //  count cannot express it, and laying out by cell index would put the
        //  switch after the last dial.
        //
        //  Two shapes, and they are the two the model decides between:
        //   - six dials (no formant branch): one per slot, CUTOFF is cell 1 and
        //     the row reads straight through;
        //   - five dials + the switch: slot 1 is the switch's, the five skip it
        //     and keep slots 0 and 2..5, so a dial never moves when the model
        //     changes - the switch appears beside the same five.
        void layoutFlipGrid (const Row& row, juce::Rectangle<int> area, int cellH,
                             bool slot1IsDial, int skipCell)
        {
            constexpr int kCols = 3;
            constexpr int kRows = 2;
            const int w = area.getWidth() / kCols;
            const int h = juce::jmin (cellH, juce::jmax (1, area.getHeight() / kRows));

            auto slot = [&] (int i)
            {
                return juce::Rectangle<int> (area.getX() + (i % kCols) * w,
                                             area.getY() + (i / kCols) * h, w, h);
            };

            if (! slot1IsDial && formantFlip_ != nullptr && formantOffered_)
                formantFlip_->setBounds (slot (1));

            //  Which slot each placed dial goes to, in reading order. Slot 1 is
            //  the switch's whenever the switch exists, so it drops out of the
            //  list and a dial never moves when the model changes.
            static constexpr int kWithSlot1[6] = { 0, 1, 2, 3, 4, 5 };
            static constexpr int kWithoutSlot1[5] = { 0, 2, 3, 4, 5 };
            const int* order = slot1IsDial ? kWithSlot1 : kWithoutSlot1;
            const int slots = slot1IsDial ? 6 : 5;

            //  skipCell is the CUTOFF dial on a model whose switch has taken its
            //  slot: the cell exists (it is in the spec) but not on this page.
            int placed = 0;
            for (int i = 0; i < (int) row.cells.size() && placed < slots; ++i)
            {
                if (i == skipCell)
                    continue;
                row.cells[(size_t) i].comp->setBounds (slot (order[placed]));
                ++placed;
            }
        }

        //  On to the formant five, or back. Not a rebuild: the cells already
        //  exist on both sides, so this only decides which five are on screen -
        //  which is also why it costs one re-layout and not a row construction.
        void toggleFormantPage()
        {
            if (! formantOffered_ || formantFlip_ == nullptr)
                return;
            formantPage_ = ! formantPage_;
            formantFlip_->setOn (formantPage_);
            //  The cells under the pointer just changed identity, so every
            //  rectangle publishDests() wrote for the old page is now the wrong
            //  answer to "where does a modulator land".
            invalidateDests();
            resized();
        }

        void layoutChips (juce::Rectangle<int> area)
        {
            // Nothing to lay out when the group selector is a tab strip: the
            // train places it in the name row, on a line of its own, where it
            // is the same height as the name chips beside it instead of a
            // 24px pill squeezed under them. The plain chip below is the only
            // shape that still lives in this row.
            if (groupTabs_ != nullptr)
                return;

            if (groupChip_ == nullptr)
                return;

            // One chip, so there is nothing to divide. It takes the width its
            // own label asks for, is capped at the column so a long group name
            // cannot run off the edge, and sits against the left where a label
            // belongs - the old row spread three pills across the full width,
            // which is what made it read as a segmented control.
            //
            // It is a plain label when there is only one group, because a chip
            // that opens a one-entry menu is furniture with no job.
            const int w = juce::jmin (area.getWidth() - 2 * kChipPad,
                                      groupChip_->preferredWidth());
            groupChip_->setBounds (area.getX() + kChipPad, area.getY(),
                                   juce::jmax (24, w), area.getHeight());
        }

        //  The filter's routing chips, on the row under the picture.
        //
        //  They used to sit in the band - the 20px strip an oscillator spends on
        //  its frame bar - because both answer "where in the module is this
        //  going". That band now holds the filter's own CUTOFF bar, so the chips
        //  moved down one row, onto the line the oscillators use for their group
        //  strip. That is the row the two columns actually have in common: an
        //  oscillator puts TONE|SHAPE there, the filter puts OSC1..SMP.
        void layoutInputChips (juce::Rectangle<int> strip)
        {
            const bool chipsShareInputRow = groupChip_ != nullptr;

            if (chipsShareInputRow)
            {
                const int gw = juce::jmin (strip.getWidth() / 2,
                                           groupChip_->preferredWidth());
                groupChip_->setBounds (strip.getRight() - gw, strip.getY(),
                                       gw, strip.getHeight());
                // More than a chip's own pad: these are two different controls
                // sharing a line, not two entries of one row, and 3px ran them
                // together at this column width.
                strip.removeFromRight (gw + kInputGroupGap);
            }

            // Widths are proportional to what each chip's label needs, not an
            // equal split. An equal split gave every chip the same share and
            // welded the outer two to the column's edges, which read as one long
            // bar rather than as four buttons.
            const int n = juce::jmax (1, inputChips_.size());
            auto widthOf = [] (juce::Component* c)
            {
                return juce::jmax (1, static_cast<train::Chip*> (c)->preferredWidth());
            };
            int want = 0;
            for (auto* c : inputChips_)
                want += widthOf (c);

            const int avail = strip.getWidth() - (n - 1) * kChipGap;
            int x = strip.getX();
            for (int i = 0; i < n; ++i)
            {
                // The last chip takes whatever is left, so rounding never leaves
                // a stray pixel at the right edge of the row.
                const int w = (i == n - 1)
                                ? (strip.getRight() - x)
                                : juce::roundToInt ((double) avail
                                                    * (double) widthOf (inputChips_[i])
                                                    / (double) want);
                inputChips_[i]->setBounds (x, strip.getY(), juce::jmax (1, w),
                                           strip.getHeight());
                x += w + kChipGap;
            }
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

        // The one cell in the whole train whose existence depends on another
        // parameter's value: the oscillator's DISTORTION PHASE slider.
        //
        // Vital hides the same slider for every distortion type that does not
        // read it - setDistortionPhaseVisible(usesDistortionPhase(type)), called
        // from oscillator_section.cpp:982 (the whole-state load) and :1087 (a
        // type picked from the menu). usesDistortionPhase (synth_oscillator.cpp
        // :1198) names the six that do: Sync, Formant, Quantize, Bend, Squeeze,
        // Pulse Width. In DistortionType that is exactly 1..6 (kSync ..
        // kPulseWidth, synth_oscillator.h:116-131), so the test is a range
        // rather than a list of six names that could drift apart from the enum.
        //
        // Hiding is *all* this does. layoutRow() counts cells, not visible ones,
        // so the grid keeps its shape and only the slider's own square goes
        // blank - which is why this needs no change to the shared layout code.
        // Vital reflows the row instead. That would mean teaching every group's
        // layout to skip cells, for one cell in one group - and it would slide
        // the six sliders beside it sideways under the reader's hand the moment
        // the distortion type changed, which is worse than a gap.
        bool cellShown (const Cell& c) const
        {
            //  Everything is placed. The distortion phase used to be hidden
            //  until a distortion type was chosen, which was right when it was a
            //  dial in a grid - but it is now a rail between the MORPH and DIST
            //  dials, and hiding it would shrink the MORPH column by 20px every
            //  time the type changed. It stays in place and goes quiet instead;
            //  see PhaseStrip::setActive.
            juce::ignoreUnused (c);
            return true;
        }

        // The poll is what catches a distortion-type change. The type is written
        // by this column's own menu, by automation, or by a preset load, and
        // none of those three paths report back to the slider that has to follow
        // it - the same reason every other cell in the row reads itself here.
        void syncDistortionPhase()
        {
            //  On the filter the "current group" is the grid's second page, and
            //  its cells are only on screen while the FORMANT switch is on them.
            //  Without this the poll - which runs after every model and every
            //  frame - would put the five formant dials back on top of the
            //  filter's own five, one frame after the switch took them away.
            const bool showGroup = cutoffBar_ == nullptr || formantPage_;
            for (auto& c : currentGroup().cells)
                c.comp->setVisible (showGroup && cellShown (c));
        }

        static void matrix (juce::Component* comp, const std::function<void()>& fn)
        {
            if (auto* t = dynamic_cast<moddrag::ModDropTarget*> (comp))
                t->setShowInMatrixHandler (fn);
        }

        void applyAlpha()
        {
            //  Two reasons a cell can be quiet: the module is switched off, or
            //  nothing is reading that particular control (see controlIsDead -
            //  the filter's cutoff/resonance/drive/keytrack under the formant
            //  model). They multiply, because they are independent statements.
            auto alphaFor = [this] (const Cell& c)
            {
                float a = moduleOn_ ? 1.0f : 0.42f;
                if (controlIsDead (proc_, c.name))
                    a *= 0.5f;
                return a;
            };

            for (auto& c : primary_.cells)
                c.comp->setAlpha (alphaFor (c));
            for (auto& group : secondary_)
                for (auto& c : group.row.cells)
                    c.comp->setAlpha (alphaFor (c));

            //  The cutoff strip is the same parameter as the CUTOFF dial, so it
            //  cannot read live while the dial reads dead.
            if (cutoffBar_ != nullptr)
                cutoffBar_->setAlpha (controlIsDead (proc_, activePrefix() + "cutoff")
                                          ? 0.45f : 1.0f);
        }

        ErraSynthAudioProcessor& proc_;
        ColumnSpec spec_;
        // What each gated group's control said when the rows were last built, in
        // spec order (one entry per group with a gateParam). The poll compares
        // against it: a filter model that changed under the chips has to rebuild
        // the strip, and re-reading a control every frame to find that out is
        // cheaper than rebuilding the rows every frame to avoid asking.
        std::vector<int> gateSeen_;
        std::unique_ptr<EngineView> view_;
        // The frame bar, on the strip band with the routing chips (resized()).
        // Owned here rather than by the view because it is a column-level row,
        // not picture furniture - see the constructor. Null on every column
        // without an oscillator picture.
        std::unique_ptr<WaveFrameBar> frameBar_;

        //  The filter's cutoff, as a bar rather than a dial (see the constructor
        //  and ParamBarCell). Owned here for the same reason frameBar_ is: it is
        //  a column-level row, not picture furniture, and it has to sit on the
        //  band the oscillator's frame axis uses.
        std::unique_ptr<ParamBarCell> cutoffBar_;

        //  The dial grid's sixth cell on the filter column: the switch between
        //  the filter's own five and the formant model's five. Null everywhere
        //  else - it is not a parameter and has no Cell, so it is owned and
        //  placed by hand (layoutFlipGrid).
        std::unique_ptr<train::FormantFlip> formantFlip_;
        //  Whether the current model offers that second page, i.e. whether the
        //  gated FORMANT group survived buildRows. False keeps the switch off
        //  screen and - more importantly - keeps its slot empty rather than
        //  letting the dials close up and re-shuffle on a model change.
        bool formantOffered_ = false;
        //  Which of the two pages the five dial slots are showing. Separate from
        //  selectedGroup_, which says which group the column *would* edit: on
        //  this column the group is always the formant one when it exists, and
        //  what changes is whether it is the page on screen.
        bool formantPage_ = false;
        //  Index of the CUTOFF cell inside `primary_` (see buildRows). It is the
        //  one dial that leaves the row when the FORMANT switch needs its slot.
        size_t cutoffCell_ = (size_t) -1;

        //  True once this column's first row became readout bars (see
        //  buildCompactRow). The stripe is reserved either way; this is what
        //  decides whether anything is drawn in it.
        bool compactRow_ = false;
        // Non-owning: view_ owns the view. Only set when that view is a WaveView,
        // which is the same test the bar's existence is keyed off.
        WaveView* waveView_ = nullptr;
        // Non-owning, and deliberately NOT a unique_ptr: the bar is a value
        // member of the view. The view is destroyed before this column's own
        // members (view_ is declared above it), so the pointer is never stale.
        WavetableBar* nameBar_ = nullptr;
        //  True when nameBar_ belongs on the stripe under the name row rather
        //  than on the name row itself: an oscillator's strip IS its name row,
        //  a filter's is the model selector that fills the stripe the readout
        //  bars use on the oscillators. layoutStrip() only places the former
        //  (through onSwitch(), which is null on a paired column), so the
        //  stripe case is laid out in resized().
        bool nameBarInStripe_ = false;
        Accent accent_;
        std::unique_ptr<ControlSwitch> onSwitch_;

        juce::OwnedArray<juce::Component> cells_;
        // Non-owning on purpose: the chips in this row are owned by their own
        // unique_ptrs (groupChip_ below is the only one left). An OwnedArray
        // here would be a second owner and would double-free the chip when the
        // column is destroyed - which is what made FL crash on minimise.
        juce::Array<juce::Component*> chips_;
        juce::OwnedArray<juce::Component> inputChips_;

        // The group selector, one of two shapes and never both.
        //
        // More than one group: a tab strip of the group names, one lit. One
        // group: a plain chip that names it, with no menu behind it (there is
        // nowhere to go) and no chevron (there is no affordance to promise).
        // chips_ merely points at whichever was built; these unique_ptrs own
        // them.
        std::unique_ptr<train::Chip> groupChip_;
        std::unique_ptr<train::PairTabs> groupTabs_;
        // The merged column's tab strip (null on every single-module column).
        std::unique_ptr<train::PairTabs> tabs_;
        bool paired_ = false;
        int activeTab_ = 0;
        Row primary_;
        std::vector<Group> secondary_;
        juce::String selectedGroup_;
        // The TRANSPOSE + TUNE pair of an oscillator, wrapped in one "PITCH"
        // bracket. Empty for every other column. See resized().
        juce::Rectangle<int> pitchGroup_;
        // The word drawn over that pair, and - because the two cells' own
        // captions are hidden under it - the name their floating readouts go
        // out under as well. One constant for both, so the bubble cannot end up
        // naming a control something the strip above it does not say.
        static constexpr const char* kBracketCaption = "PITCH";
        bool moduleOn_ = true;
        bool dumpedDests_ = false;

        static constexpr int kTrainGap = 3;
        // The two knob rows are the same height, and what sets it now is the
        // caption plus the dial and nothing else.
        //
        // A cell's budget is kKnobLabel + the dial: 34 - 11 = 23. These lines
        // read 46 until the value stopped being resident, and 46 was
        // 11 + 12 + 23 - the readout box was the middle term. It is not in the
        // cell at all now: it appears under the caption while the control is
        // hovered or held (see KnobCell::setFloatingReadout), which is what buys
        // back the 12 per row, and the dial is exactly the dial it was at 46.
        //
        // Which half to drop was the whole question, and it is not the caption:
        // the caption is how you know which dial you are looking at, and on this
        // row the numbers are the half a floating readout can give back. The
        // dock's dim tier makes the same trade at the same 34 (see
        // ControlKnob::setCompact) - caption kept, readout dropped, dial 23 - so
        // a train cell now has the shape a dock cell has had all along. The two
        // still carry separate flags on purpose: the dock has no number because
        // its cell is small, and the train has none because the number moved.
        //
        // 23 clears both of the collar's limits (moddrag::kCollarMinDialSize
        // asks for 22, and below about 19 collarOf() stops finding a band at all
        // - the rim falls inside the hub and there is no width to have). The two
        // rows are the same height for that reason: they were 46 and 38 once,
        // and the 8px between them was the difference between a row that had the
        // collar gesture and one that did not.
        //
        // 34 -> 49 (2026-10-12). The column is a fixed 309 and the stack under
        // the picture is the only part of it that can move, so every pixel the
        // group strip gave back landed here: kTrainGroupH fell 34 -> 22 and
        // these two rows took all twelve of it, plus the 18 the column had been
        // leaving unused at its bottom. 49 - 11 = 38 is what the dial gets, and
        // it is the first time the dial has been off the collar's floor
        // (moddrag::kCollarMinDialSize asks for 22): the modulation ring had
        // about 2px of band at 23 and has 17 at 38, which is the measurement
        // that says this change bought a gesture and not just a bigger circle.
        static constexpr int kTrainPrimaryH = 49;
        //  The oscillator's readout line, Serum's way: four bars on one stripe
        //  under the name row. 18: at 22 the bars still read as boxes, and the
        //  9pt label over a 10.5pt value fits with 2px above and below.
        static constexpr int kCompactH = 18;
        static constexpr int kTrainSecondaryH = 49;
        // What kTrainSecondaryH measured when kPictureMaxH was set. The picture
        // gives back the difference, on the columns that carry the row - see
        // resized() for why it is the picture that pays.
        //
        // Re-baselined with the row, and it has to be: left at 38 it would have
        // charged the picture 11 of the 12 the strip gave up, so the dials would
        // have grown by a smaller wave box - the trade the page has been making
        // since the row grew the first time. This time the room came from the
        // strip and the spare and the picture was not asked for anything, and
        // the baseline is how that is stated: paid comes out 0, and
        // 30 + 131 + 3 + 16 + 3 + 22 + 3 + 49 + 3 + 49 is 309 exactly - the
        // column is full with nothing left over for the first time.
        static constexpr int kTrainSecondaryBaseH = 49;
        // The strip band: the filter's routing chips on the column that has
        // them, empty on the ones that do not.
        //
        // This is the row the filter's OSC1..SMP used to sit *under*: they had
        // a 16px kTrainInputH row of their own, plus the 3px gap above it, and
        // those 19px put every row under them - the TYPE | FORMANT strip and
        // both knob rows - out of step with the oscillators'. One band, every
        // column, same line: that is what makes four columns read as one grid.
        // 16 and not 24: the band is a strip you read *across* - one frame axis
        // on the oscillators, one routing row on the filter - and neither needs
        // a full chip's height to say what it is. Taking 8px off it is what pays
        // for the taller pictures below (see kPictureMaxH), and the two things
        // it holds are built to shrink with it rather than merely fit: the
        // chip's pill radius is half its height, and the unison ladder is
        // measured from its own box (see kChipLadderInset), so a shorter band
        // reads as the same two controls drawn tighter, not as two controls
        // squashed into a row too small for them.
        //  20, not 16: the frame bar's band has to be bar(18) + gap(2). At 16
        //  with kFrameBarH raised to 22 the bar asked for more height than the
        //  band had and was laid out at zero - "the bottom bar disappeared".
        static constexpr int kTrainChipH = 20;
        // What the band's bottom row is: the frame bar on an oscillator, the
        // routing chips on the filter. Both are laid to this height so the two
        // halves of the train sit on one line, and both are lifted by
        // kFrameBarGap so they clear the row below them.
        //
        // kFrameBarH is deliberately shorter than kTrainChipH rather than equal
        // to it: the band is the *slot*, and a 16px slot with a 14px control in
        // it is what leaves the 2px of air that keeps the control off the group
        // strip. Naming the two separately also means a chip drawn here and a
        // bar drawn here can never be asked for different heights.
        //  22, not 14: the modulation lane lives below the bar rather than
        //  inside it. At 14 the band had to share the control's own rectangle
        //  and read as a piece of chrome laid over it; 14 for the bar + 8 for
        //  the lane is the version that stops competing with the thumb.
        static constexpr int kFrameBarH   = 18;
        static constexpr int kFrameBarGap = 2;
        // The group strip's row, under the picture.
        //
        // *Every* column with a second axis draws it here now: the oscillators'
        // WAVETABLE | UNISON | MORPH and the filter's TYPE | FORMANT both sit on
        // this one line, under the picture, in the place where the picture's own
        // furniture used to be. The columns that have no second axis still
        // reserve the row and draw nothing, so the knobs below stay level across
        // the whole train.
        //
        // 34 -> 22 (2026-10-12). The row was paying for two lines it no longer
        // draws. 34 comes from the days when a strip carried a group line under
        // its label row - label 16 + gap 4 + line 14 - but that is the
        // hasGroups() path, and every group strip in the train now sets
        // groupsExternal(true) instead, which makes hasGroups() false and lets
        // PairTabs::preferredHeight() state what it really wants: kGroupLineH,
        // 14. The widget was never asking for the other 20.
        //
        // What actually fills the row is one paintGroups() track, and that is
        // drawn from the rectangle it is handed (corner radius half its height,
        // segments as tall as the row, one 10pt string centred in each), so the
        // row's height IS the track's height and there is nothing inside it that
        // needs 34. 22 is the 14 a 10pt string wants plus 4 of air above and
        // below, and the guard in paintGroups is only `height < 6`.
        //
        // The height is zero-sum, which is what makes this worth doing: the
        // column is a fixed 309. The rows under this one grew by 15 each, so 30
        // in all, and the books balance as 12 (this row) + 18 (the strip the
        // column had been leaving empty at its bottom) = 30. What that costs is
        // the bottom margin - there is none left - and the picture is not
        // touched: it keeps its 131.
        static constexpr int kTrainGroupH = 22;
        // No kTrainTabH here: a strip's height belongs to whoever lays it out -
        // the page for the name row's tabs, this class for the group row. This
        // class used to carry a second, unused copy at 22, which read as "the
        // strip is 22 tall" while the page was handing out 34.

        // The header the train lays out above every column: the name row, and
        // nothing else.
        //
        // It used to be two lines - the name row and a strip row under it - and
        // that second line is where the tab strips lived. They have all moved
        // down under the picture (see kTrainGroupH), so all that is left up here
        // is the name: OSC 1 / OSC 2 / OSC 3, and for the filter the
        // FILTER 1 | FILTER 2 pair that took the place of its "FILTER" chip.
        // The column skips this much before placing its picture, and every
        // column skips the same amount, so the pictures all start at the same y.
        //
        // 26 + 4 is ModuleTrainPage's kTrainNameH + its kTrainGap, spelled out
        // rather than named: those two belong to the page, which is the class
        // that lays the name row out, and reaching across for them from here is
        // what produced the mismatched constants this file has been bitten by
        // before. Both are stated as numbers the two classes agree on.
        //
        // The second term is now 1, not 4: the name row and the readout stripe
        // under it were the only two rows on this column that did not share a
        // gap (6px against 3px everywhere else), and kTrainGap could not simply
        // be lowered because it doubles as the horizontal spacing between the
        // four columns. Separating the two is what lets this read as 3 / 3.
        static constexpr int kTrainHeaderH = 26 + 1;

        // Clear space between the input chips and the group chip when they
        // share the filter's routing row. Wider than kChipPad on purpose: the
        // two are separate controls on one line, and a chip's own 3px pad is
        // the spacing for entries *within* a row, not between two rows that
        // happen to sit at the same height.
        static constexpr int kInputGroupGap = 10;

        // The column's picture, at most. This is the column's only flexible
        // part, so it is what decides how tall a column is and therefore how
        // much page the train needs:
        //
        //   3 margin + 17 bar + 2 gap + 11 caption + 2 margin-top
        //   + 70 plot + 2 margin + 1+12+1 frame bar + 3 margin       = 104
        //   ... and 131 - 104 = 27 of headroom the box hands to the plot.
        //
        // The bar and the caption are the picture's own furniture and are paid
        // first, because at this height the strip is a real part of the cost -
        // 31 of the 104 - and leaving it out is how a "70px picture" quietly
        // becomes a 70px box with 39px of waveform in it. 70 is what is left,
        // and it is the smallest the waveform can be at this width and still be
        // read as a shape: a full cycle across 167px - 45 for a 4096-sample
        // frame at the top of the range - is a flat line at 40 and a wave at 70.
        //
        // 123 and not 104: the routing chips used to own a 16px row plus its
        // 3px gap on the filter column alone, and giving that row back to the
        // strip band every column shares (see kTrainChipH) frees 19px under
        // each picture. Spending them here - on the picture, which is the one
        // part of a column with something to show in its spare room - is what
        // keeps the strip row and the two knob rows where they were instead of
        // floating them upward, and what makes the filter's picture and the
        // oscillators' grow by the same amount, so their bottom edges stay
        // level. 104 + 19 = 123, and the plot under the furniture grows 70 ->
        // 89: a taller wave is the whole point of taking the row away from a
        // chip strip.
        //
        // It is a cap and not a request, so a column that is not given even this
        // much shrinks with the box instead of overflowing, and the two 56s
        // below are the floor it will not go under.
        // 131 and not 123: the strip band lost 8px of its own (see
        // kTrainChipH), and that 8px is spent here, on the one part of a column
        // with something to show in its spare room. The filter's picture and the
        // oscillators' grow by the same amount because they are handed the same
        // band from the same rectangle, so their bottom edges stay level - which
        // is the property the whole grid rests on. 123 + 8 = 131, and the plot
        // under the furniture grows 89 -> 97: a taller wave is the whole point
        // of taking the height off a chip strip.
        //
        // 2026-10-05: this is a ceiling now, not the height every picture gets.
        // kTrainSecondaryH grew by 8 so its dials could carry a modulation
        // collar, and a column's stack already filled the page exactly - so the
        // picture is what hands the 8 back. resized() works the cap out from
        // what the stack below actually asks for, which is why only a column
        // with a secondary row gives anything up: 131 stays 131 without one and
        // becomes 123 with one. Raising this constant will not make those
        // pictures taller; it only lifts the ceiling they are measured against.
        // 131 stays 131. The bar's 17px moved out of the picture and into the
        // name row, so the picture is free to grow - but NOT by raising this
        // ceiling: the column's budget is already spent. 279 of column height,
        // minus the 140 the rows below the picture ask for (16 + 4 + 22 + 49 +
        // 49), leaves 139 - and at 139 the PITCH row loses the last 8px it had.
        // Measured: at 139 the picture is 239x139 and the PITCH captions are cut
        // in half; that cut is pre-existing at the page's bottom edge and this
        // change does not get to make it worse for a wave that has already
        // gained 30px from the bar alone.
        // 103: the second dial row is back, and it is paid for out of the
        // picture. 309 = 30 (name) + 24 + 4 (stripe) + 103 + 4 + 16 (strip band)
        // + 4 + 22 (group) + 4 + 98 (two dial rows). It was 156 when there was
        // one row; 49 of the 53 lost went to the row, 4 to the gap above it.
        static constexpr int kPictureMaxH = 109;

        // Space around and between the group pills. Without it the row read as
        // one continuous bar rather than as separate buttons.
        static constexpr int kChipGap = 6;
        static constexpr int kChipPad = 3;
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

        //  See ModuleColumn::invalidateWavetablePicture. The page is the only
        //  handle the editor keeps on these columns, so the walk happens here.
        void invalidateWavetablePictures()
        {
            for (auto& column : columns_)
                if (column != nullptr)
                    column->invalidateWavetablePicture();
        }

        void syncFromEngine()
        {
            // The name strip's rectangles, published from the poll rather than
            // from resized(): resized() runs during layout, when the strip is
            // not on screen yet and the guard would drop every line. The group
            // strips are published from here too now that they are the train's
            // to lay out rather than the column's.
            if (moddrag::traceEnabled() && isShowing())
                for (int i = 0; i < stripChips_.size(); ++i)
                    if (stripChips_[i]->isShowing())
                        moddrag::trace ("namechip  " + stripChips_[i]->getName()
                                        + "  screen "
                                        + stripChips_[i]->getScreenBounds().toString());

            if (moddrag::traceEnabled() && isShowing())
                for (auto& c : columns_)
                {
                    // Both strips a column can carry, under their own labels so
                    // a trace tells them apart: the name row's tabs (the
                    // filter's FILTER 1 | 2) and the group row's (every
                    // oscillator's WAVETABLE | ... and the filter's TYPE | ...).
                    if (auto* tabs = c->nameRowStrip())
                        moddrag::trace ("nametabs  " + c->title()
                                        + "  screen " + tabs->getScreenBounds().toString());
                    if (auto* tabs = c->externalGroupStrip())
                        moddrag::trace ("grouptabs " + c->title()
                                        + "  screen " + tabs->getScreenBounds().toString());
                }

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

        // Double clicking an oscillator's picture asks the editor to open the
        // wavetable editor on it. `fn` takes the 0-based oscillator index. The
        // handler is passed by value rather than captured so a later install
        // replaces it - the same shape as setShowInMatrixHandler above.
        void setWavetableEditHandler (std::function<void (int)> fn)
        {
            for (auto& c : columns_)
                c->onWavetableEdit = fn;
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (osui::metrics::kPageEdgeX, 0);

            // The name row, as one rectangle at the top.
            //
            // It is measured here ONLY to hand layoutStrip() the geometry it
            // draws the name chips and the name row's strip into. The columns
            // are NOT pushed below it: a column's own coordinates start at the
            // top of the page and it skips the header itself (kTrainHeaderH in
            // ModuleColumn::resized). Pushing the column down as well - which is
            // what this did - made every column skip the header twice, and the
            // 70px of dead space above the picture that left is what the eye
            // read as "why is there so much empty room up there".
            //
            // There used to be a second row here, the tab strips'. Every group
            // strip has since moved under the picture (ModuleColumn::resized,
            // kTrainGroupH), so the header is the name row and nothing else and
            // this measures the name row and nothing else. The second rectangle
            // stays in the call because layoutStrip still takes it - see the
            // ignoreUnused there - but nothing is laid out in it.
            auto strip = r.removeFromTop (kTrainNameH);
            //  1, not kTrainGap: this gap is vertical (name row -> the next
            //  row) while kTrainGap is horizontal (column to column). Sharing
            //  one constant made the column read 6px above the stripe and 3px
            //  below it. ModuleColumn::resized agrees with this number - see
            //  kTrainHeaderH there.
            r.removeFromTop (1);
            auto groupRow = r.removeFromTop (0);

            // The columns get the whole page, not what is left under the
            // header: their own removeFromTop(kTrainHeaderH) is what reserves
            // that room, and they have to start at the same y the name chips
            // in layoutStrip() are placed against, or the two coordinate
            // systems disagree by the height of the header.
            auto colArea = getLocalBounds().reduced (osui::metrics::kPageEdgeX, 0);

            // The sketch's widths, with any leftover pixel spread over the
            // widest columns rather than left as a ragged gap on the right.
            //
            // The columns go down FIRST: the name row's strip of a column is a
            // child of that column, so laying it out needs the column's own
            // position already set. Doing it the other way round gave the strip
            // last frame's y, which on the first pass is zero.
            const int n = (int) columns_.size();
            const int gapTotal = (n - 1) * kTrainGap;
            int widthsTotal = 0;
            for (int w : widths_)
                widthsTotal += w;
            const int slack = juce::jmax (0, colArea.getWidth() - gapTotal - widthsTotal);
            int x = colArea.getX();
            for (int i = 0; i < n; ++i)
            {
                const int wide = wideCount();
                const int w = widths_[(size_t) i] + (i < wide ? slack / wide : 0);
                columns_[(size_t) i]->setBounds (x, colArea.getY(), w, colArea.getHeight());
                x += w + kTrainGap;
            }

            layoutStrip (strip, groupRow);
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
            // Every column in the train now has a view: OSC -> WaveView,
            // SAMPLE -> SampleView, FILTER -> FilterResponseView. This branch
            // is the guard for a future column that wants to draw its own art
            // (the module's paint() already runs with no view_).
            return nullptr;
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
                // An oscillator's chip shows the number only: the wavetable's
                // name now sits beside it on the same row, and "OSC" would eat
                // the width that name needs (see layoutStrip). The full title
                // stays the component's name, so the trace line and anything
                // that looks for "OSC 1" are unaffected.
                juce::String chipText = c->title();
                if (c->nameBar() != nullptr)
                    chipText = chipText.fromLastOccurrenceOf (" ", false, false).trim();

                auto* chip = new train::Chip (chipText, c->title().startsWith ("FILTER")
                                                              ? kAccentFilter.base
                                                              : kAccentOsc.base, true);
                stripChips_.add (chip);
                chip->setName (c->title());
                addAndMakeVisible (chip);
                // A column can drop its name chip (ColumnSpec::hideName). The
                // chip is still built and kept in stripChips_ so the array
                // stays index-parallel with columns_ - layoutStrip() and the
                // click wiring below both walk the two together - it is just
                // never shown. The row it would have sat in stays reserved:
                // ModuleColumn::resized() skips kTrainHeaderH unconditionally,
                // so the pictures still line up.
                //
                // The hide is set AFTER addAndMakeVisible on purpose:
                // addAndMakeVisible() calls setVisible(true), so hiding first
                // left the chip on screen - the FILTER column kept its name
                // label until this was reordered.
                chip->setVisible (! c->hidesName());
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

        void layoutStrip (juce::Rectangle<int> area, juce::Rectangle<int> groupRow)
        {
            // `groupRow` is unused now that every group strip lives under the
            // picture (the column lays those out itself - see
            // ModuleColumn::resized). Kept in the signature because resized()
            // still measures the row and the two rectangles are stated together;
            // dropping the parameter would mean re-deriving the name row's y
            // from the page's own arithmetic in two places.
            juce::ignoreUnused (groupRow);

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

                // The name row's strip, for the one column whose strip belongs
                // there: the filter's FILTER 1 | FILTER 2 pair. Its "name" is
                // which of the two filters you are looking at, so it belongs on
                // the name line, not on a line of its own under it - and putting
                // it there is what makes the filter's picture start level with
                // the oscillators'.
                //
                // The strip is a CHILD OF THE COLUMN, so its bounds are in the
                // column's coordinates, and a column's coordinates start at the
                // top of the page (see resized(): the columns are given the
                // whole page and skip the header themselves). The name row is
                // therefore column-local y=1, and the strip fills it, sized the
                // same way the name chip above is so the two line up.
                //  3px top and bottom, not 1. The row is 26 and the strip filled
                //  it edge to edge at y=1/h=24, which left half a pixel of page
                //  above the outline - at 150% the four headers read as clipped
                //  by the page's top edge rather than as sitting under it.
                //  Taking 2px off the strip buys that gap back; the label is
                //  13px and still has 7px of slack around it.
                if (auto* strip = columns_[(size_t) i]->nameRowStrip())
                    strip->setBounds (osui::metrics::kPageEdgeX, 3,
                                      w - 2 * osui::metrics::kPageEdgeX, kTrainNameH - 6);

                // Everything else the column keeps up here is nothing: the group
                // strips all moved under the picture. headerStrip() still
                // answers for a column that has one left, but no column in the
                // train does now - the filter's tabs went to the name row
                // (nameRowStrip above) and every group strip was handed off.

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

                    int chipW = w - 2 - d - 5;

                    //  An oscillator's row IS the wavetable's name bar (U2): the
                    //  strip draws the plate and colours it by the module's
                    //  on/off, so there is no chip to the left of it and no dot
                    //  on top of it. Both still exist - the chip is what names
                    //  the module in the trace, the switch is what owns the
                    //  parameter - they are simply given no room.
                    //
                    //  The bar is a child of the COLUMN, so its rectangle is
                    //  column-local, and a column's coordinates start at the top
                    //  of the page, which is why its y is 1 here.
                    if (auto* bar = columns_[(size_t) i]->nameBar())
                    {
                        //  Same horizontal inset as everything under it (see
                        //  ModuleColumn::resized, which reduces by kPageEdgeX).
                        //  It used to start at column x=1 while the readout
                        //  stripes below started at x=8, so the bar read as a
                        //  lid wider than the column it capped.
                        bar->setBounds (osui::metrics::kPageEdgeX, 3,
                                        w - 2 * osui::metrics::kPageEdgeX, kTrainNameH - 6);
                        chipW = 0;
                        s->setVisible (false);

                        //  The strip carries the module switch as a dot, because
                        //  on this row it shares the width with the wavetable's
                        //  name - there is no plate left to click.
                        ModuleColumn* column = columns_[(size_t) i].get();
                        bar->setModuleDotVisible (true);
                        bar->onToggleModule = [this, column]
                        {
                            ControlSwitch* sw = column->onSwitch();
                            if (sw == nullptr)
                                return;

                            const std::string param = sw->paramName();
                            proc_.setControlValue (
                                param, engineRawValue (proc_, param) >= 0.5f ? 0.0f : 1.0f);
                        };
                    }

                    stripChips_[i]->setBounds (x + 2 + d + 3, area.getY() + 1,
                                               chipW, area.getHeight() - 2);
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
            auto r = getLocalBounds().reduced (osui::metrics::kPageEdgeX, 0);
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
        // Two header lines at the top of every column: the name chip's line and
        // the group tab strip's. See resized(). This is the height the strip is
        // laid out at, and it must be at least PairTabs::kTabStripH - a strip
        // with a group line needs its label row plus the gap plus the line, and
        // a taller strip than that is just more empty header.
        static constexpr int kTrainTabH = 34;
    };
}
