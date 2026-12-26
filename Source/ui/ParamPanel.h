#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <set>
#include <vector>
#include <string>
#include "ControlCells.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "Shapes.h"
#include "PanelLayouts.h"
#include "Visualisers.h"

// ============================================================================
//  ParamPanel - a titled module box whose contents are generated.
//
//  A panel is handed a Layout: a list of functional groups, each naming its
//  parameters. The panel builds a knob, a dropdown or a switch for every one of
//  them from its ValueDetails, captions the group, and lays the groups out top
//  to bottom with each group keeping its own column count.
//
//  This is what makes "every parameter has a control" affordable, while still
//  reading like a designed panel rather than an alphabetical dump: the order on
//  screen is the order the signal flows, and a parameter the engine exposes but
//  the layout forgets still gets a control in the trailing MORE group.
// ============================================================================
namespace osui
{
    inline bool hasEngineControl (ErraSynthAudioProcessor& p, const std::string& name)
    {
        return p.engine().getControls().count (name) > 0;
    }

    class ParamPanel : public juce::Component
    {
    public:
        ParamPanel (ErraSynthAudioProcessor& proc,
                    juce::String title,
                    const Layout& layout,
                    Accent accent,
                    const std::string& onParam = std::string(),
                    int maxColumnsPerGroup = 8,
                    bool showHeader = true,
                    bool fitColumns = false,
                    bool compact = false)
            : proc_ (proc), title_ (std::move (title)), accent_ (accent),
              maxColumns_ (juce::jmax (1, maxColumnsPerGroup)), showHeader_ (showHeader),
              fitColumns_ (fitColumns), compact_ (compact)
        {
            if (! onParam.empty() && hasEngineControl (proc, onParam))
            {
                onSwitch_ = std::make_unique<ControlSwitch> (proc, onParam, accent.base);
                addAndMakeVisible (*onSwitch_);
            }

            for (const auto& group : layout)
            {
                Row row;
                row.title = group.title;
                row.columns = group.columns;

                for (const auto& name : group.params)
                {
                    if (name == onParam || ! hasEngineControl (proc, name))
                        continue;
                    if (! claimed_.insert (name).second)      // no duplicates across groups
                        continue;

                    const auto* d = detailsFor (name);
                    if (d == nullptr)
                        continue;

                    // Build in the concrete type so the SyncCell* is a real
                    // upcast. From a Component* it would not be a static_cast at
                    // all: Component and SyncCell are unrelated bases.
                    juce::Component* comp = nullptr;
                    SyncCell* sync = nullptr;
                    // What this cell needs from the layout. A knob needs room
                    // for a dial; a dropdown or a switch does not, and costing
                    // them the same is what forced every panel to be tall.
                    int ideal = osui::metrics::kShortCellH;

                    // See ModuleTrain::buildRow: `*_transpose_quantize` is a
                    // 13-bit semitone mask with no label table, so both rules
                    // below decline it. Without this branch it is a knob reading
                    // 0..8191, which is not a shape that can express the value.
                    if (juce::String (name).endsWith ("transpose_quantize"))
                    {
                        auto* c = new QuantizeCell (proc, name, accent.base);
                        comp = c;
                        sync = c;
                    }
                    else if (isSwitch (*d))
                    {
                        auto* c = new SwitchCell (proc, name, accent.base);
                        comp = c;
                        sync = c;
                    }
                    else if (isChoice (*d))
                    {
                        auto* c = new ChoiceCell (proc, name, accent.base);
                        // A dropdown has no dial to lose, so it keeps its height;
                        // what it changes in a compact panel is which edge its
                        // caption hangs off, so that the dock's dim band reads as
                        // one row of cells instead of two staggered ones.
                        c->setCompact (compact_);
                        comp = c;
                        sync = c;
                    }
                    else
                    {
                        auto* c = new KnobCell (proc, name, accent.base, accent.tip);
                        c->setCompact (compact_);
                        // The number stops sitting under the dial here: it comes
                        // back as the editor's floating readout while the control
                        // is hovered or held. See setFloatingReadouts for why
                        // this is the panel's default and not a caller's choice.
                        c->setFloatingReadout (floatingReadouts_);
                        comp = c;
                        sync = c;
                        ideal = compact_ ? osui::metrics::kCompactCellH
                                         : knobCellH_;
                    }

                    addAndMakeVisible (*comp);
                    cells_.add (comp);
                    cellNames_.push_back (name);
                    row.comps.push_back (comp);
                    row.syncs.push_back (sync);
                    row.ideal.push_back (ideal);
                }

                if (row.comps.empty())
                    continue;

                if (! row.title.isEmpty())
                {
                    row.label = new juce::Label();
                    row.label->setText (row.title, juce::dontSendNotification);
                    row.label->setFont (osui::labelFont (10.0f));
                    //  Recorded, not set: the group heading wears the section's
                    //  accent, and a raw setColour froze it at the launch skin's
                    //  accent - so on SAMPLE the three headings stayed teal under
                    //  a skin whose accent is blue (847 px on a NeuLight -> stock
                    //  switch). The slot is per group rather than per panel, so
                    //  each label records its own.
                    ostheme::skinColour (*row.label, juce::Label::textColourId,
                                         accent.base, 0.88f);
                    row.label->setJustificationType (juce::Justification::centredLeft);
                    row.label->setInterceptsMouseClicks (false, false);
                    addAndMakeVisible (*row.label);
                    labels_.add (row.label);
                }

                rows_.push_back (std::move (row));
            }

            moduleOn_ = onSwitch_ == nullptr || onSwitch_->getToggleState();
        }

        // A panel can carry one picture above its controls - the wavetable
        // waveform, an envelope curve, an LFO's shape. It takes the top of the
        // content area but is never allowed to squeeze the controls out, and if
        // what is left is too thin to read it is hidden rather than drawn as a
        // sliver.
        // Where the header view sits. `Top` is the shape every caller was
        // written against: a picture above the controls, spending a slice of the
        // panel's height. `Left` is for a page that is nearly all width - the
        // picture takes a full-height column instead and the controls keep the
        // rest. The sample page asked for it because a picture stacked on top of
        // four rows of dials spends the one dimension that page does not have.
        enum class HeaderSide { Top, Left };

        void setSampleMapping (bool active)
        {
            sampleMapping_ = active;
            if (! globals_)
            {
                globals_ = std::make_unique<juce::TextButton>();
                globals_->setTooltip ("Show or hide sampler controls for all zones.");
                globals_->onClick = [this] { expanded_ = ! expanded_; resized(); repaint(); };
                addChildComponent (*globals_);
            }
            resized();
            repaint();
        }

        void setHeaderView (std::unique_ptr<EngineView> view, int extent,
                            HeaderSide side = HeaderSide::Top)
        {
            headerView_ = std::move (view);
            sampleFace_ = side == HeaderSide::Left ? dynamic_cast<SampleView*> (headerView_.get()) : nullptr;
            headerHeight_ = extent;
            headerSide_ = side;
            if (side == HeaderSide::Left)
                for (auto& row : rows_)
                {
                    if (row.label)
                    {
                        row.label->setFont (osui::valueFont (11.0f));
                        ostheme::skinColour (*row.label, juce::Label::textColourId, osui::kHeadingText);
                    }
                    for (auto* cell : row.comps)
                        if (auto* sw = dynamic_cast<SwitchCell*> (cell)) sw->setDockOutline (true);
                }

            if (headerView_ != nullptr)
                addAndMakeVisible (*headerView_);

            resized();
        }

        // Re-reads every control from the engine. Driven by the editor's timer,
        // which is also how a preset load or an external edit reaches the UI.
        void syncFromEngine()
        {
            if (headerView_ != nullptr)
                headerView_->syncFromEngine();

            if (sampleFace_ && sampleScope_ != sampleFace_->zoneScope())
            {
                sampleScope_ = sampleFace_->zoneScope();
                repaint (0, 0, getWidth(), osui::metrics::kPanelHeader);
            }

            // The module switch is a plain ControlSwitch rather than a SyncCell,
            // so it is not in rows_. It needs polling here because its state is
            // set during construction, before the component is on screen, and a
            // repaint at that point does nothing - which would leave an
            // already-enabled module looking switched off.
            if (onSwitch_ != nullptr)
                onSwitch_->syncFromEngine();

            for (auto& row : rows_)
                for (auto* s : row.syncs)
                    s->syncFromEngine();

            const bool on = onSwitch_ == nullptr || onSwitch_->getToggleState();
            if (on != moduleOn_)
            {
                moduleOn_ = on;
                repaint();
            }

            //  Every poll, not only when the module switch moves: a control also
            //  goes dead when a *sibling* changes - the LFO's SOURCE, the filter's
            //  model - and that arrives down this same pipe. setAlpha() early-outs
            //  on an unchanged value, so the common frame costs a loop and no
            //  repaint.
            applyAlpha();

            // Once, after the panel is on screen, so a test can find a drop
            // target by reading its rectangle rather than by deriving the layout
            // from three levels of arithmetic and getting it wrong.
            if (! dumpedLayout_ && moddrag::traceEnabled() && isShowing())
            {
                dumpedLayout_ = true;
                for (auto* c : cells_)
                    if (auto* target = dynamic_cast<moddrag::ModDropTarget*> (c))
                        if (target->acceptsDrop())
                            moddrag::trace ("dest        " + juce::String (target->destination())
                                            + "  screen " + c->getScreenBounds().toString());
            }
        }

        // While a source is being dragged, every control that could take it
        // wears a quiet outline. Without that the drag is a guess: the engine
        // knows which controls have a modulation input and the user does not.
        void setDropHintVisible (bool on)
        {
            for (auto* c : cells_)
                if (auto* target = dynamic_cast<moddrag::ModDropTarget*> (c))
                    on ? target->beginDragHint() : target->endDragHint();
        }

        // The dock's dim tier, as opposed to the module switch above: these
        // controls are second-tier parameters of a source that is switched on,
        // so this is about which half of the source a block is for and not about
        // whether the control works. Everything here still edits, still takes a
        // modulation drop, still shows its own modulation band - it is simply
        // not the half you are meant to be looking at.
        void setDimmed (bool on)
        {
            if (on == dimmed_)
                return;

            dimmed_ = on;
            for (auto* cell : cells_)
                if (auto* sw = dynamic_cast<SwitchCell*> (cell))
                    sw->setDockOutline (on);
            applyAlpha();
        }

        // ---- where a knob's number lives -------------------------------------
        //  Not under the dial. Every knob this panel builds reads its value out
        //  through the editor's floating readout instead - up while the control
        //  is hovered or held, gone when the pointer leaves (see
        //  KnobCell::setFloatingReadout and ValueBubble).
        //
        //  Default on, and applied as each cell is built rather than by the
        //  caller that wanted it, because "every parameter has a control" is a
        //  promise about the whole editor or it is nothing: one panel that
        //  forgot would be the one panel whose knobs still carry a standing
        //  number, and the rule would read as an inconsistency rather than as a
        //  style. A caller that wants the old behaviour back has this setter.
        //
        //  It is not only a text change. Hiding the readout is NoTextBox, and
        //  NoTextBox hands the whole cell to the dial - the LookAndFeel sizes
        //  the dial from the rectangle the slider was given (see
        //  ErraSynthLookAndFeel::drawRotarySlider), so the 12px the readout held
        //  go into the dial and it is drawn that much bigger. That is the point
        //  rather than a side effect: what the readout was spending was dial.
        void setFloatingReadouts (bool on)
        {
            if (on == floatingReadouts_)
                return;

            floatingReadouts_ = on;

            for (auto* c : cells_)
                if (auto* knob = dynamic_cast<KnobCell*> (c))
                    knob->setFloatingReadout (on);
        }

        //  How tall a dial cell is, in this panel.
        //
        //  A page asks this before it places anything (naturalHeight), so the
        //  number has to live on the panel rather than be derived at layout
        //  time. The SETTINGS overlay is the one caller: it has a fixed plate to
        //  fit and three panels across it at once, which is eight pixels less per
        //  dial row than a page that may scroll (see metrics::kOverlayCellH).
        //
        //  Applied to the rows already built, so it works whichever order the
        //  caller does it in - the overlay sets it once and adds panels before
        //  and after that line.
        void setKnobCellHeight (int h)
        {
            const int want = juce::jmax (osui::metrics::kMinCellH, h);

            if (want == knobCellH_)
                return;

            knobCellH_ = want;

            //  "Costs more than a switch" is the test for "is a dial": a
            //  dropdown and a switch are kShortCellH and must keep it - they have
            //  no dial to lose and would read as a label squeezed into a box.
            for (auto& row : rows_)
                for (auto& cell : row.ideal)
                    if (cell > osui::metrics::kShortCellH)
                        cell = knobCellH_;

            resized();
        }

        // Where a cell's "Show in matrix" goes. Applied to the cells that exist
        // now, which is why the editor calls it after the pages are built - the
        // alternative is threading the callback through every cell constructor,
        // and every layout function that makes one.
        void setShowInMatrixHandler (std::function<void()> fn)
        {
            for (auto* c : cells_)
                if (auto* target = dynamic_cast<moddrag::ModDropTarget*> (c))
                    target->setShowInMatrixHandler (fn);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto header = showHeader_ ? r.removeFromTop (osui::metrics::kPanelHeader)
                                      : juce::Rectangle<int> (r.getX(), r.getY(), r.getWidth(), 0);
            if (onSwitch_ != nullptr && showHeader_)
            {
                //  Left end, where the painted lamp used to be. The switch sat at
                //  the right and the lamp at the left, and both answered the same
                //  question - "is this module on" - so a header that owned a
                //  switch showed two dots, one of which could not be pressed.
                //  The live control takes the spot the dead one had.
                const int d = juce::jmin (header.getHeight() - 6, 15);
                onSwitch_->setBounds (juce::Rectangle<int> (d, d)
                                        .withCentre ({ header.getX() + kSwitchCentreX,
                                                       header.getCentreY() }));
            }

            auto content = r.reduced (osui::metrics::kCellPad, 2);
            if (globals_)
            {
                const bool wide = sampleMapping_ && content.getWidth() >= 920;
                globals_->setVisible (wide);
                int count = 0;
                for (auto& row : rows_)
                {
                    if (row.label) row.label->setVisible (! wide);
                    for (auto* cell : row.comps)
                    {
                        cell->setVisible (! wide || expanded_);
                        ++count;
                    }
                }
                if (wide)
                {
                    globals_->setButtonText (expanded_ ? "Hide controls" : "Show controls");
                    globals_->setBounds (header.removeFromRight (118).reduced (5, 2));
                    dividers_.clear();
                    auto strip = content.removeFromBottom (expanded_ ? 52 : 0);
                    headerView_->setVisible (true);
                    headerView_->setBounds (content);
                    if (expanded_)
                        for (auto& row : rows_)
                            for (auto* cell : row.comps)
                                cell->setBounds (strip.removeFromLeft (strip.getWidth() / count--));
                    return;
                }
            }

            if (headerView_ != nullptr)
            {
                // The picture is asked for first, and the controls keep at least
                // one readable row plus its caption under a top-mounted picture,
                // or one readable grid beside a side-mounted one. A short panel
                // therefore shrinks the picture rather than reducing the controls
                // to labels with no dials, which is how the OSC page used to end
                // up with 25px cells and nothing drawn in them.
                const bool onLeft = (headerSide_ == HeaderSide::Left);
                const int keep = onLeft
                    ? juce::jmin (content.getWidth() / 2, kSideHeaderMinContentW)
                    : osui::metrics::kGoodCellH + osui::metrics::kGroupCaption;
                const int room = juce::jmax (0, (onLeft ? content.getWidth()
                                                        : content.getHeight()) - keep);
                const int extent = juce::jmin (headerHeight_, room);
                headerView_->setVisible (extent > 12);
                if (extent > 12)
                {
                    if (onLeft)
                    {
                        headerView_->setBounds (content.removeFromLeft (extent));
                        content.removeFromLeft (osui::metrics::kViewGap);
                    }
                    else
                    {
                        headerView_->setBounds (content.removeFromTop (extent));
                        content.removeFromTop (osui::metrics::kViewGap);
                    }
                }
            }

            if (rows_.empty() || content.getWidth() <= 0 || content.getHeight() <= 0)
                return;

            // A caption is a fixed cost now rather than a fraction of a row.
            // Charging each group 0.4 of a row meant that once the rows grew tall
            // enough to hold a dial the captions were 32px each, and that space
            // came straight out of the knobs.
            int captionTotal = 0;
            int idealTotal = 0;
            int gridRowTotal = 0;
            std::vector<int> cols ((size_t) rows_.size(), 1);
            std::vector<int> groupH ((size_t) rows_.size(), 0);
            std::vector<int> gridRows_ ((size_t) rows_.size(), 1);

            for (size_t i = 0; i < rows_.size(); ++i)
            {
                // The caption is not the group's, so it is not in its budget:
                // handing the whole band to a group that also has a title line
                // would let it pick a column count one row too tall.
                const int groupBudget = content.getHeight()
                                      - (rows_[i].label != nullptr ? osui::metrics::kGroupCaption : 0);
                cols[i] = columnsFor (rows_[i], content.getWidth(), groupBudget);
                gridRows_[i] = gridRows (rows_[i], cols[i]);
                groupH[i] = groupHeight (rows_[i], cols[i]);

                if (rows_[i].label != nullptr)
                    captionTotal += osui::metrics::kGroupCaption;
                idealTotal += groupH[i];
                gridRowTotal += gridRows_[i];
            }

            const int avail = content.getHeight() - captionTotal;
            if (avail <= 0 || idealTotal <= 0 || gridRowTotal <= 0)
                return;

            // One factor for the whole panel, so the groups keep their relative
            // sizes: above 1 when a taller panel shares the row and this one is
            // stretched to match, below 1 when the page could not afford the
            // natural height. Floored per grid row, so the failure mode of an
            // under-sized panel is a clipped knob rather than an invisible one.
            const double factor = (double) avail / (double) idealTotal;

            // A group never grows past the size this project calls a readable
            // knob. A page that hands this panel more room than it asked for is
            // matching a taller panel beside it, and letting the difference run
            // all the way in would put a 94px dial in the short panel on the
            // same row as a 41px dial in the tall one.
            auto blocksFor = [&] (size_t i)
            {
                const int captionH = rows_[i].label != nullptr ? osui::metrics::kGroupCaption : 0;
                const int naturalH = captionH + juce::roundToInt (groupH[i] * factor);

                // What one cell of this panel is worth. A compact panel - the
                // dock's dim band - is the same structure with the readout taken
                // out of the cell, so both its target and its floor come down
                // together; leaving the floor at kMinCellH would ask a 34px band
                // for 48px and clip the caption off the bottom of it.
                const int goodH  = compact_ ? osui::metrics::kCompactCellH
                                            : osui::metrics::kGoodCellH;
                const int floorH = compact_ ? osui::metrics::kCompactCellH
                                            : osui::metrics::kMinCellH;
                const int capH = captionH + gridRows_[i] * goodH;

                // The floor is only where there is a dial to lose. A group of
                // dropdowns is happy at kShortCellH, and demanding the knob
                // floor for it was not merely wasteful: in the dock's 96px
                // band, a two-row group of dropdowns asked for 12 + 2*48 = 108px
                // and got 92, so the cap pushed the second row off the bottom.
                const int perRow = juce::jmin (floorH,
                                               juce::jmax (1, groupH[i] / juce::jmax (1, gridRows_[i])));
                const int minH = captionH + gridRows_[i] * perRow;
                return juce::jlimit (minH, capH, naturalH);
            };

            int planned = 0;
            for (size_t i = 0; i < rows_.size(); ++i)
                planned += blocksFor (i);

            dividers_.clear();
            // What is left over after the cap normally becomes air, split above
            // and below, which is the difference between a panel that looks
            // centred and one that looks unfinished. Only up to a point: a big
            // leftover means this panel was stretched to a taller neighbour's
            // height, and centring content that short inside a box that tall
            // pushes its first group past the fold. That is how the GLOBAL panel
            // came to draw nothing at all - it shared a row with a seven-row
            // MORE, its two groups landed 380px down, and the page only ever
            // showed its title bar. So a big leftover keeps one caption of air at
            // the top and the rest falls under the last group.
            //
            //  "Big" was one caption's worth of half - i.e. it only ever split
            //  when the leftover was under 24px, which is not the case anyone
            //  sees. The leftover on a real page is 40-60px (the SAMPLE page: its
            //  last dial row ended at 483 while the page ended at 536), and the
            //  old rule parked all of it under the last row - the page then reads
            //  as one that stopped early, and it was the one thing the pages
            //  looked unalike in: the OSC train ends within a dozen pixels of its
            //  page, these left 53. The split is now allowed up to six captions
            //  (72px), which covers every page's slack and still refuses the
            //  stretched-neighbour case by a wide margin.
            const int air = juce::jmax (0, content.getHeight() - planned);
            const int lead = air <= 6 * osui::metrics::kGroupCaption
                                 ? air / 2
                                 : osui::metrics::kGroupCaption;
            int y = content.getY() + lead;
            for (size_t i = 0; i < rows_.size(); ++i)
            {
                auto& row = rows_[i];
                const int captionH = row.label != nullptr ? osui::metrics::kGroupCaption : 0;
                if (row.label != nullptr)
                    row.label->setVisible (true);

                auto block = juce::Rectangle<int> (content.getX(), y, content.getWidth(),
                                                   blocksFor (i));
                if (row.label != nullptr)
                {
                    row.label->setBounds (block.removeFromTop (captionH).reduced (6, 0));
                    // Group headings are the one run of text the caption trace
                    // (ControlCells' traceFit) never saw: they are Labels the
                    // panel owns, not a cell's caption. Reported under a "row:"
                    // key so the same probe reads both in one pass.
                    moddrag::traceFit (*row.label, "row:" + row.title);
                }

                const int cellW = block.getWidth() / juce::jmax (1, cols[i]);
                const int cellH = juce::jmax (1, block.getHeight() / gridRows_[i]);

                // The extra FINE dial in LFO Keytrack mode leaves the trigger
                // menu too narrow for Sustain Envelope. Take its extra width
                // equally from the two small dials at the end of this row.
                const auto* first = row.comps.empty() ? nullptr : dynamic_cast<ChoiceCell*> (row.comps.front());
                const bool keytrackRow = compact_ && cols[i] == 5 && row.comps.size() == 5 && first
                                       && juce::String (first->destination()).endsWith ("_sync_type");
                const int spare = keytrackRow ? juce::jlimit (0, 9, (90 - cellW + 1) / 2) : 0;
                int x = block.getX();
                for (size_t c = 0; c < row.comps.size(); ++c)
                {
                    if (c % (size_t) cols[i] == 0) x = block.getX();
                    const int width = cellW + (c == 0 ? spare * 2 : c >= 3 ? -spare : 0);
                    row.comps[c]->setBounds (x, block.getY() + (int) (c / (size_t) cols[i]) * cellH,
                                             width, cellH);
                    x += width;
                }
                y = block.getBottom();
                dividers_.push_back (y - 1);
            }
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            // ---- neumorphic path --------------------------------------------
            //  The plate is the page's own colour and is read by its shading, not
            //  by a border or a darker header band. The corner is the card role
            //  in both branches now - the flat one has no "5.0f" to find, because
            //  the number lives in NeuStyle's role shares.
            if (neu::on())
            {
                //  Named as a card rather than handed a 5. Under a skin the role
                //  resolves against the skin's radius (0.6 / 1.2 shares), so a
                //  build that says 8 gets 9.6 here instead of staying at 5 while
                //  everything else around it grows.
                const auto panel = getLocalBounds().toFloat().reduced (1.5f);
                neu::raised (g, panel, osui::shapes::r_card, osui::kWidgetBg,
                             1.0f, neu::Corner::Card);

                if (showHeader_)
                {
                    auto header = panel.withHeight ((float) osui::metrics::kPanelHeader);

                    // A lamp replaces the bar that used to sit across the top: it
                    // carries the same signal (this module is on) without putting
                    // a second colour on a surface that has to read as one.
                    //
                    // Painted only when the panel has no switch of its own. A
                    // panel with an `on`-param gets the live control in this very
                    // spot (resized), and drawing the lamp underneath it is what
                    // put two dots on the header - a lamp that could not be
                    // pressed and a switch that could, both saying "off".
                    if (onSwitch_ == nullptr)
                    {
                        const float d = 7.0f;
                        const juce::Rectangle<float> lamp (header.getX() + 10.0f,
                                                           header.getCentreY() - d * 0.5f, d, d);
                        g.setColour (accent_.base.withAlpha (moduleOn_ ? 1.0f : 0.32f));
                        g.fillEllipse (lamp);
                    }

                    g.setColour (moduleOn_ ? osui::kHeadingText : osui::kOffText);
                    g.setFont (osui::uifont::font (osui::metrics::kFontTitle, true));
                    g.drawText (title_,
                                header.withTrimmedLeft (titleIndent (23.0f))
                                      .withTrimmedRight (22).toNearestInt(),
                                juce::Justification::centredLeft, false);
                }

                // Group rules stay, but faint: they are the only structure left
                // once the outline is gone, and at 0.13 they read as a change of
                // surface rather than as a line drawn on one.
                g.setColour (osui::kBody.withAlpha (0.13f));
                for (int dividerY : dividers_)
                    g.fillRect (10.0f, (float) dividerY, (float) getWidth() - 20.0f, 1.0f);
                return;
            }

            // ---- flat path: the stock look, unchanged -----------------------
            //  One radius for the plate, its header and its outline. They are
            //  the same contour drawn three times: a header that picked its own
            //  number would put its top corners a pixel inside the plate's, and
            //  an outline that picked its own would cut a sliver off the fill.
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            const float rCard = osui::shapes::radius (neu::Corner::Card, full,
                                                      osui::shapes::r_card);

            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (full, rCard);

            // No header: the caller is a tab strip or a dock row that already
            // names this module, and 22px of title bar on top of a 96px row of
            // knobs is 22px the knobs do not get.
            if (showHeader_)
            {
                auto header = full.removeFromTop ((float) osui::metrics::kPanelHeader);

                g.setColour (osui::kHeadingBg.withAlpha (moduleOn_ ? 1.0f : 0.6f));
                g.fillRoundedRectangle (header, rCard);

                //  Square off the header's bottom corners. The cover has to be
                //  exactly as tall as the corner: stop one pixel short and the
                //  last pixel of the arc is left behind as two small ears.
                g.setColour (osui::kWidgetBg);
                g.fillRect (header.withTop (header.getBottom() - rCard));

                //  The 3px accent rule is the flat skin's lamp: same signal, same
                //  position. It disappears when a real switch stands there.
                if (onSwitch_ == nullptr)
                {
                    const auto rule = header.withWidth (3.0f);
                    g.setColour (accent_.base.withAlpha (moduleOn_ ? 1.0f : 0.4f));
                    g.fillRoundedRectangle (rule, osui::shapes::r_pill (rule));
                }

                g.setColour (moduleOn_ ? osui::kHeadingText : osui::kOffText);
                g.setFont (osui::uifont::font (osui::metrics::kFontTitle, true));
                g.drawText (title_, header.withTrimmedLeft (titleIndent (8.0f))
                                         .withTrimmedRight (22),
                            juce::Justification::centredLeft, false);
            }

            //  Re-derived, not `full`: removeFromTop above left `full` holding
            //  only the body, and an outline drawn on that stops halfway down.
            g.setColour (accent_.base.withAlpha (moduleOn_ ? 0.35f : 0.12f));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), rCard, 1.0f);

            // A hairline under each group reads faster than the captions alone
            // once a panel holds five of them. Positions come from resized().
            g.setColour (osui::kBody.withAlpha (0.22f));
            for (int dividerY : dividers_)
                g.fillRect (7.0f, (float) dividerY, (float) getWidth() - 14.0f, 1.0f);
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            if (! showHeader_ || ! sampleFace_ || ! sampleFace_->isVisible() || sampleScope_.isEmpty()) return;
            ostheme::SectionScope sectionScope (*this);
            const bool wideMap = globals_ && globals_->isVisible();
            const int x = wideMap ? globals_->getX() - 86 : sampleFace_->getRight() + osui::metrics::kViewGap + 11;
            g.setFont (osui::valueFont (12.0f));
            g.setColour (accent_.base);
            g.drawText ("ALL ZONES", x, 0, 80, osui::metrics::kPanelHeader,
                        juce::Justification::centredLeft, false);
            if (! sampleMapping_ && x > 180)
            {
                g.setFont (osui::labelFont (12.0f));
                g.setColour (osui::kBodyText);
                g.drawText (sampleScope_, 102, 0, x - 114, osui::metrics::kPanelHeader,
                            juce::Justification::centredLeft, true);
            }
        }

        const juce::String& title() const { return title_; }

        // What this panel wants to be, in pixels, at the width it will be given.
        //
        // The page sums these instead of dividing a fixed height between its
        // panels, which is the whole reason the OSC page's knobs stopped being
        // drawn: four panels shared 570px, so each cell had 25px, and a knob cell
        // spends 25px on its caption and readout before the dial gets anything.
        //
        // Width matters because it decides the column count, and the column count
        // decides how many grid rows a group needs.
        int naturalHeight (int width) const
        {
            const int contentWidth = juce::jmax (1, width - 2 * osui::metrics::kCellPad);
            int content = 0;

            // A side-mounted picture is exactly as tall as the rows beside it, so
            // it asks for no height of its own - charging it here would make the
            // panel taller than the rows it is trying to sit level with.
            if (headerView_ != nullptr && headerSide_ == HeaderSide::Top)
                content += headerHeight_ + osui::metrics::kViewGap;

            for (const auto& row : rows_)
            {
                if (row.label != nullptr)
                    content += osui::metrics::kGroupCaption;
                // No height to fit, so the column count is chosen on width
                // alone - naturalHeight is what a page asks before deciding how
                // much to give, and a page scrolls rather than wrapping groups.
                content += groupHeight (row, columnsFor (row, contentWidth, kNoHeightLimit));
            }

            if (content == 0)
                content = osui::metrics::kGroupCaption + osui::metrics::kGoodCellH;

            // 4 = the two pixels resized() takes off the top and the bottom
            return (showHeader_ ? osui::metrics::kPanelHeader : 0) + content + 4;
        }

    private:
        struct Row
        {
            juce::String title;
            juce::Label* label = nullptr;             // owned by labels_
            std::vector<juce::Component*> comps;      // owned by cells_
            std::vector<SyncCell*> syncs;
            std::vector<int> ideal;                   // per cell, what it needs vertically
            int columns = 0;
        };

        // "Do not care how tall you have to be" for a caller that is measuring
        // rather than placing.
        static constexpr int kNoHeightLimit = 1 << 20;

        // One place that decides how loud a cell is, because two callers ask:
        // the module switch, which is the difference between a module that is in
        // the sound and one that is not, and the dock's dim band, which is the
        // difference between the half of a source you work in and the half you
        // set once.
        //
        // Inside the dim band a mode control - a dropdown or a switch - keeps
        // full strength while the dials around it dim. A dropdown at half
        // contrast reads as disabled rather than as secondary, and the mode is
        // what decides what the dial above it means: "Tempo" against "Hz" is
        // not a set-once footnote, it is half of what the frequency dial says.
        void applyAlpha()
        {
            for (int i = 0; i < cells_.size(); ++i)
            {
                auto* c = cells_.getUnchecked (i);
                const bool mode = dynamic_cast<SwitchCell*> (c) != nullptr
                               || dynamic_cast<ChoiceCell*> (c) != nullptr;

                // Active secondary dials should stay clearer than bypassed modules.
                constexpr float dockDialAlpha = 0.86f;
                float a = dimmed_ ? (mode ? 1.0f : dockDialAlpha)
                                  : (moduleOn_ ? 1.0f : kModuleOffAlpha);
                if (i < (int) cellNames_.size()
                    && controlIsDead (proc_, cellNames_[(size_t) i]))
                    a = kDormantAlpha;

                c->setAlpha (a);
            }
        }

        static int gridRows (const Row& row, int cols)
        {
            const int c = juce::jmax (1, cols);
            return juce::jmax (1, ((int) row.comps.size() + c - 1) / c);
        }

        // Height this group needs, summed over its grid rows. A row is as tall as
        // its tallest cell, so a group of switches next to one knob costs the
        // knob's height for the row they share and the switch height for the rest.
        static int groupHeight (const Row& row, int cols)
        {
            const int n = (int) row.comps.size();
            const int c = juce::jmax (1, cols);
            int total = 0;

            for (int i = 0; i < n; i += c)
            {
                int tallest = osui::metrics::kShortCellH;
                for (int j = i; j < juce::jmin (i + c, n); ++j)
                    tallest = juce::jmax (tallest, row.ideal[(size_t) j]);
                total += tallest;
            }

            return juce::jmax (1, total);
        }

        // The layout's column count wins when it has one; otherwise pick the one
        // that leaves the biggest knob, with a floor on the cell size so the
        // readout and dropdowns do not collapse into ellipses.
        //
        // `fitColumns_` overrides even an explicit count, and only the dock sets
        // it. A page group is sized for a page; the dock hands the same groups
        // less height and a third of the width, where "LFO RATE" in four columns
        // is four dropdowns 60px wide - and 60px of dropdown shows the first
        // letter of "Trigger". So the count is chosen from both budgets: rows
        // must fit `availableHeight`, and each column must be wide enough to
        // read. When those two disagree the height wins, because a cell that is
        // narrow is legible-ish and a cell that is off the bottom is gone.
        int columnsFor (const Row& row, int availableWidth, int availableHeight) const
        {
            const int n = (int) row.comps.size();
            if (n <= 0)
                return 1;

            const int cap = juce::jmin (n, juce::jmax (row.columns, maxColumns_));
            if (row.columns > 0 && ! fitColumns_)
                return juce::jmin (n, row.columns);

            constexpr double minCellW = 46.0;
            if (! fitColumns_)
            {
                int best = juce::jmin (n, maxColumns_);
                double bestScore = -1.0e9;
                for (int c = 1; c <= cap; ++c)
                {
                    const int rows = (n + c - 1) / c;
                    const double cellW = availableWidth / (double) c;
                    const double cellH = 64.0;         // the panel divides the height later
                    const double knob = juce::jmin (cellW, cellH - 28.0);
                    double score = knob;
                    if (cellW < minCellW)
                        score -= (minCellW - cellW) * 1.2;
                    if (score > bestScore)
                    {
                        bestScore = score;
                        best = c;
                    }
                }
                return juce::jmax (1, best);
            }

            constexpr double readableCellW = 64.0;

            // The fewest rows that fit the height means the most columns that
            // fit the height: the loop counts up and takes the first that does.
            // If nothing fits, the whole group is laid out in one column and the
            // panel will scroll or clip on its own terms.
            int tallestFitting = 0;
            for (int c = 1; c <= cap; ++c)
                if (groupHeight (row, c) <= availableHeight)
                {
                    tallestFitting = c;
                    break;
                }

            for (int c = cap; c >= 1; --c)
                if (groupHeight (row, c) <= availableHeight
                    && availableWidth / (double) c >= readableCellW)
                    return c;

            return juce::jmax (1, tallestFitting);
        }

        ErraSynthAudioProcessor& proc_;
        juce::String title_;
        Accent accent_;
        int maxColumns_;
        std::vector<Row> rows_;
        std::vector<int> dividers_;               // y of each group's bottom edge
        juce::OwnedArray<juce::Component> cells_;
        // Which parameter each of those cells edits, in the same order. The alpha
        // pass needs it: "is anything reading this control right now" is a
        // question about a parameter, and the cells themselves are four
        // different classes with their names private.
        std::vector<std::string> cellNames_;
        juce::OwnedArray<juce::Label> labels_;
        std::set<std::string> claimed_;
        std::unique_ptr<ControlSwitch> onSwitch_;
        // The narrowest strip of controls a side-mounted picture may leave
        // behind. A little over three 90px grids - enough for the sample page's
        // widest group (PLAYBACK's four switches) to stay on one line.
        static constexpr int kSideHeaderMinContentW = 300;

        //  Where a panel's own switch sits on the header. It is the centre the
        //  painted lamp used to occupy (header inset 10 + half its 7px disc +
        //  the 1.5px plate inset), so moving the live control here replaces the
        //  lamp instead of joining it.
        static constexpr int kSwitchCentreX = 15;

        //  The title's left margin. `withoutSwitch` is what this skin used
        //  before - 23 for the lamp's disc, 8 for the flat rule - and a header
        //  that has a switch pushes out to 26 so the lamp's socket ring (drawn
        //  2.5px outside the disc while the module is on) does not touch the
        //  first letter.
        float titleIndent (float withoutSwitch) const
        {
            return onSwitch_ != nullptr ? 26.0f : withoutSwitch;
        }

        std::unique_ptr<EngineView> headerView_;
        SampleView* sampleFace_ = nullptr; // owned by headerView_
        juce::String sampleScope_;
        int headerHeight_ = 0;
        std::unique_ptr<juce::TextButton> globals_;
        bool sampleMapping_ = false, expanded_ = false;
        HeaderSide headerSide_ = HeaderSide::Top;
        bool moduleOn_ = true;
        bool dumpedLayout_ = false;
        bool showHeader_ = true;
        bool fitColumns_ = false;
        bool compact_ = false;
        bool dimmed_ = false;
        // A knob's number goes in the floating readout instead of under the
        // dial. On by default - see setFloatingReadouts.
        bool floatingReadouts_ = true;
        //  What a dial cell costs vertically here. The standing value is what a
        //  page that may scroll asks for; the overlay lowers it once, before the
        //  grid is measured. See setKnobCellHeight.
        int knobCellH_ = osui::metrics::kGoodCellH;
    };
}
