#include "OpenSynthEditor.h"
#include "ImportReport.h"
#include "synth_constants.h"          // vital::kMaxModulationConnections

// ============================================================================
//  PresetBar
// ============================================================================
namespace osui
{
    PresetBar::PresetBar (OpenSynthAudioProcessor& proc) : proc_ (proc)
    {
        import_.setColour (juce::TextButton::buttonColourId, osui::kHeadingBg);
        import_.setColour (juce::TextButton::textColourOffId, osui::kHeadingText);
        import_.onClick = [this] { if (onImport != nullptr) onImport(); };
        addAndMakeVisible (import_);

        // Sits next to IMPORT because it is about the last import, and it is on
        // the bar rather than on a tab because a preset that lost half its
        // modulation should be able to say so wherever you happen to be.
        report_.setColour (juce::TextButton::buttonColourId, osui::kHeadingBg);
        report_.setColour (juce::TextButton::textColourOffId,
                           osui::kBodyText.withAlpha (0.8f));
        report_.onClick = [this] { if (onReport != nullptr) onReport(); };
        addAndMakeVisible (report_);

        preset_.setFont (osui::valueFont (13.0f));
        preset_.setColour (juce::Label::textColourId, osui::kHeadingText);
        preset_.setMinimumHorizontalScale (0.6f);
        addAndMakeVisible (preset_);

        status_.setFont (osui::labelFont (11.5f));
        status_.setMinimumHorizontalScale (0.6f);
        addAndMakeVisible (status_);

        port_.setFont (osui::labelFont (11.0f));
        port_.setJustificationType (juce::Justification::centredRight);
        port_.setColour (juce::Label::textColourId, osui::kAccentVoice.base.withAlpha (0.9f));
        addAndMakeVisible (port_);

        refresh();
    }

    void PresetBar::refresh()
    {
        const juce::String name = proc_.engine().getPresetName();
        if (preset_.getText() != name)
            preset_.setText (name.isEmpty() ? juce::String ("Init") : name, juce::dontSendNotification);

        if (status_.getText() != proc_.lastImportMessage)
        {
            status_.setText (proc_.lastImportMessage, juce::dontSendNotification);
            status_.setColour (juce::Label::textColourId,
                               proc_.lastImportOk ? osui::kBodyText.withAlpha (0.75f) : osui::kDanger);
        }

        const int port = proc_.getControlPort();
        const juce::String portText = port > 0 ? ("control :" + juce::String (port)) : juce::String();
        if (port_.getText() != portText)
            port_.setText (portText, juce::dontSendNotification);

        updateReportButton();
    }

    // What the report button says. Three states, not two:
    //
    //   nothing to report   a plain REPORT, in the same colour as IMPORT
    //   mapped differently  "! n" in amber
    //   lost something      "! n" in red
    //
    // The user's preference only silences the last two. It never hides the
    // button and never empties it, because "stop telling me" and "take away my
    // way to look" are different requests and only the first was asked for.
    void PresetBar::updateReportButton()
    {
        // refresh() runs at 20 Hz. Rebuilding the report that often would be
        // wasted work - it can only change when an import rewrites the three
        // lists - so the rebuild is gated on a cheap fingerprint of them.
        const juce::String key = juce::String ((int) proc_.lastImportNotes.size()) + "/"
                               + juce::String ((int) proc_.lastImportDropped.size()) + "/"
                               + juce::String ((int) proc_.lastImportMissing.size()) + "/"
                               + proc_.lastImportMessage + "/"
                               + (osui::UiSettings::get().flagImportGaps() ? "1" : "0");
        if (key == badgeKey_)
            return;
        badgeKey_ = key;

        const auto report = importreport::build (proc_.lastImportNotes,
                                                 proc_.lastImportDropped,
                                                 proc_.lastImportMissing);
        reportTotal_ = report.total;
        const bool speak = osui::UiSettings::get().flagImportGaps() && ! report.empty();
        const bool lost = report.worst == importreport::Severity::major;

        report_.setButtonText (speak ? ("! " + juce::String (report.total))
                                     : juce::String ("REPORT"));
        report_.setColour (juce::TextButton::buttonColourId,
                           speak ? (lost ? osui::kDanger : reportui::kMinor) : osui::kHeadingBg);
        report_.setColour (juce::TextButton::textColourOffId,
                           speak ? juce::Colour (0xff14171a)
                                 : osui::kBodyText.withAlpha (0.8f));
    }

    void PresetBar::resized()
    {
        auto r = getLocalBounds().reduced (7, 5);
        import_.setBounds (r.removeFromLeft (86));
        r.removeFromLeft (12);
        port_.setBounds (r.removeFromRight (112));
        r.removeFromRight (10);
        report_.setBounds (r.removeFromRight (74));
        r.removeFromRight (10);
        preset_.setBounds (r.removeFromLeft (juce::jmin (200, r.getWidth() / 2)));
        r.removeFromLeft (12);
        status_.setBounds (r);
    }

    void PresetBar::paint (juce::Graphics& g)
    {
        g.fillAll (osui::kWidgetBg);
        g.setColour (osui::kBody.withAlpha (0.5f));
        g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
    }

    // ========================================================================
    //  ParamPage
    // ========================================================================
    ParamPanel& ParamPage::addPanel (const juce::String& title,
                                     const Layout& layout,
                                     Accent accent,
                                     const std::string& onParam)
    {
        auto* panel = new ParamPanel (proc_, title, layout, accent, onParam);
        panels_.add (panel);
        content_.addAndMakeVisible (*panel);
        entries_.push_back (panel);
        return *panel;
    }

    void ParamPage::syncFromEngine()
    {
        for (auto* p : panels_)
            p->syncFromEngine();
    }

    void ParamPage::setDropHintVisible (bool on)
    {
        for (auto* p : panels_)
            p->setDropHintVisible (on);
    }

    void ParamPage::setShowInMatrixHandler (std::function<void()> fn)
    {
        for (auto* p : panels_)
            p->setShowInMatrixHandler (fn);
    }

    void ParamPage::resized()
    {
        viewport_.setBounds (getLocalBounds());

        const int n = (int) entries_.size();
        if (n == 0)
            return;

        const int gap = osui::metrics::kPanelGap;
        // The visible width rather than the content width: content_ is sized from
        // this, so asking content_ how wide it is would be circular - and once a
        // vertical scrollbar appears it takes 10px, which is how a horizontal one
        // appears at the same time if the maths ignores it.
        const int visibleW = juce::jmax (200, viewport_.getMaximumVisibleWidth());
        const int cols = juce::jmin (gridCols_, n);
        const int rows = (n + cols - 1) / cols;
        const int cw = juce::jmax (60, (visibleW - (cols + 1) * gap) / cols);

        // A row is as tall as the tallest panel on it, and every panel on that row
        // is given that height. Panels of the same kind land on the same number,
        // so the row stays even without anything being stretched to fill a page.
        std::vector<int> rowH ((size_t) rows, 1);
        for (int i = 0; i < n; ++i)
        {
            const size_t row = (size_t) (i / cols);
            rowH[row] = juce::jmax (rowH[row], entries_[(size_t) i]->naturalHeight (cw));
        }

        int totalH = gap;
        for (int h : rowH)
            totalH += h + gap;

        content_.setSize (visibleW, totalH);

        int y = gap;
        for (int row = 0; row < rows; ++row)
        {
            for (int col = 0; col < cols; ++col)
            {
                const int i = row * cols + col;
                if (i >= n)
                    break;
                entries_[(size_t) i]->setBounds (gap + col * (cw + gap), y, cw, rowH[(size_t) row]);
            }
            y += rowH[(size_t) row] + gap;
        }
    }

    void ParamPage::paint (juce::Graphics& g)
    {
        g.fillAll (osui::kPageBg);
    }

    // ========================================================================
    //  MatrixPage
    // ========================================================================
    MatrixPage::MatrixPage (OpenSynthAudioProcessor& proc) : proc_ (proc)
    {
        viewport_.setViewedComponent (&content_, false);
        viewport_.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport_);

        const int numSlots = vital::kMaxModulationConnections;
        for (int i = 0; i < numSlots; ++i)
        {
            auto row = std::make_unique<Row>();
            const std::string base = "modulation_" + std::to_string (i + 1) + "_";

            row->cap.setFont (osui::labelFont (11.0f));
            row->cap.setColour (juce::Label::textColourId, osui::kBodyText.withAlpha (0.9f));
            row->cap.setMinimumHorizontalScale (0.6f);
            content_.addAndMakeVisible (row->cap);

            auto knobFor = [&] (const char* field) -> ControlKnob*
            {
                const std::string name = base + field;
                if (! hasEngineControl (proc_, name))
                    return nullptr;
                auto* k = new ControlKnob (proc_, name, osui::kAccentMatrix.base, osui::kAccentMatrix.tip);
                controls_.add (k);
                content_.addAndMakeVisible (*k);
                return k;
            };

            auto switchFor = [&] (const char* field) -> ControlSwitch*
            {
                const std::string name = base + field;
                if (! hasEngineControl (proc_, name))
                    return nullptr;
                auto* s = new ControlSwitch (proc_, name, osui::kAccentMatrix.base);
                controls_.add (s);
                content_.addAndMakeVisible (*s);
                return s;
            };

            row->amount  = knobFor ("amount");
            row->power   = knobFor ("power");
            row->bipolar = switchFor ("bipolar");
            row->stereo  = switchFor ("stereo");
            row->bypass  = switchFor ("bypass");

            rows_.push_back (std::move (row));
        }

        refreshCaptions();
        startTimerHz (2);              // slow poll: only the captions change
    }

    MatrixPage::~MatrixPage()
    {
        stopTimer();
    }

    void MatrixPage::timerCallback()
    {
        refreshCaptions();
    }

    void MatrixPage::refreshCaptions()
    {
        const int numSlots = vital::kMaxModulationConnections;
        std::vector<std::string> text ((size_t) numSlots);

        // ModulationConnection carries no slot number of its own, and
        // mod_connections_ is a fixed-size queue indexed by matrix slot, so the
        // order we iterate is the order the slots are in.
        int slot = 0;
        for (auto* connection : proc_.engine().getModulationConnections())
        {
            if (slot >= numSlots)
                break;

            if (connection != nullptr
                && ! (connection->source_name.empty() && connection->destination_name.empty()))
                text[(size_t) slot] = connection->source_name + "  ->  " + connection->destination_name;

            ++slot;
        }

        juce::String joined;
        for (const auto& s : text)
            joined += juce::String (s) + '|';

        if (joined == lastCaptionText_)
            return;
        lastCaptionText_ = joined;

        for (int i = 0; i < (int) rows_.size(); ++i)
        {
            const auto& s = text[(size_t) i];
            const juce::String prefix = "#" + juce::String (i + 1).paddedLeft ('0', 2) + "   ";
            const juce::String body = s.empty() ? juce::String ("--  empty") : juce::String (s);
            (*rows_[(size_t) i]).cap.setText (prefix + body, juce::dontSendNotification);
            (*rows_[(size_t) i]).cap.setColour (
                juce::Label::textColourId,
                s.empty() ? osui::kOffText : osui::kBodyText.withAlpha (0.92f));
        }
    }

    void MatrixPage::syncFromEngine()
    {
        for (auto& row : rows_)
        {
            if (row->amount != nullptr)  row->amount->syncFromEngine();
            if (row->power != nullptr)   row->power->syncFromEngine();
            if (row->bipolar != nullptr) row->bipolar->syncFromEngine();
            if (row->stereo != nullptr)  row->stereo->syncFromEngine();
            if (row->bypass != nullptr)  row->bypass->syncFromEngine();
        }
    }

    void MatrixPage::resized()
    {
        viewport_.setBounds (getLocalBounds());

        constexpr int rowHeight = 52;
        const int width = juce::jmax (420, viewport_.getMaximumVisibleWidth() - 2);
        content_.setSize (width, (int) rows_.size() * rowHeight + 8);

        int y = 4;
        for (auto& row : rows_)
        {
            auto r = juce::Rectangle<int> (4, y, content_.getWidth() - 8, rowHeight - 6);

            row->cap.setBounds (r.removeFromLeft (juce::jmin (330, r.getWidth() / 2)));

            auto place = [&r] (juce::Component* c, int w)
            {
                auto cell = r.removeFromLeft (w);
                if (c != nullptr)
                    c->setBounds (cell.reduced (2));
            };

            place (row->amount,  76);
            place (row->power,   76);
            place (row->bipolar, 46);
            place (row->stereo,  46);
            place (row->bypass,  46);

            y += rowHeight;
        }
    }

    void MatrixPage::paint (juce::Graphics& g)
    {
        g.fillAll (osui::kPageBg);
    }

    // ========================================================================
    //  ModSourceDock
    // ========================================================================
    namespace
    {
        // The families that get a block of their own, in the order they are read
        // left to right. Everything else the engine reports - the macros and the
        // performance controls, and any family a later engine adds - goes in the
        // chip strip underneath, because a family with no curve to draw does not
        // need a block's worth of height to say its name.
        const char* const kBlockOrder[] = { "ENV", "LFO", "RND" };
        const char* const kChipOrder[]  = { "MACRO", "PERF" };

        // "ENV" is not a caption either. The engine's family names are keys, and
        // these are what the block's title strip says.
        juce::String familyCaption (const juce::String& family)
        {
            static const std::pair<const char*, const char*> names[] = {
                { "ENV",   "ENVELOPES"   },
                { "LFO",   "LFOs"        },
                { "RND",   "RANDOMS"     },
                { "MACRO", "MACROS"      },
                { "PERF",  "PERFORMANCE" },
            };

            for (const auto& entry : names)
                if (family == juce::String (entry.first))
                    return juce::String (entry.second);

            return family;
        }

        // Which member of a family a tab is. A number, because eight tabs across
        // 340px have no room for the family's name eight times over and the block
        // already says it once; but "ALL" for the bare global random source, which
        // is one of the five random sources without being one of the four.
        //
        // The number comes from the source's own name and not from its position in
        // the list. Counting positions instead is how the random family came to be
        // labelled "ALL 2 3 4 5": the global source takes slot one, so random_1 is
        // the second member and got called 2.
        juce::String tabLabel (const std::string& source, int position)
        {
            if (source == "random")
                return "ALL";

            const int index = sourceIndex (source);
            return index > 0 ? juce::String (index) : juce::String (position + 1);
        }

        // How many grid rows a tier of n controls needs at the column count the
        // dock hands it. The panel re-derives this from the height it is actually
        // given, so being wrong here is a band a few pixels tall or short and
        // never an overflowing one.
        int tierRows (int count, int columns)
        {
            return count <= 0 ? 0 : (count + columns - 1) / columns;
        }
    }

    // ---- Block ------------------------------------------------------------

    ModSourceDock::Block::Block (OpenSynthAudioProcessor& proc, const Family& family)
        : proc_ (proc), family_ (family)
    {
        buildTabs();
    }

    std::string ModSourceDock::Block::selectedSource() const
    {
        if (selected_ < 0 || selected_ >= (int) family_.members.size())
            return std::string();

        return family_.members[(size_t) selected_];
    }

    juce::Rectangle<int> ModSourceDock::Block::titleScreenBounds() const
    {
        return titleArea_.translated (getScreenPosition().x, getScreenPosition().y);
    }

    juce::Rectangle<int> ModSourceDock::Block::panelScreenBounds (int index) const
    {
        if (index < 0 || index >= panels_.size())
            return juce::Rectangle<int>();

        return panels_[index]->getScreenBounds();
    }

    // The curve editor the dock publishes handles for. Found by asking rather
    // than remembered, because the block behind it is rebuilt on every tab click
    // and a pointer kept across that rebuild is a pointer into freed memory.
    LfoCurveEditor* ModSourceDock::lfoCurve()
    {
        for (auto* block : blocks_)
            if (auto* curve = dynamic_cast<LfoCurveEditor*> (block->curve()))
                return curve;

        return nullptr;
    }

    juce::String ModSourceDock::selectedMembers() const
    {
        juce::String out;
        for (auto* block : blocks_)
            out << block->familyTitle() << ':' << block->selectedSource().c_str() << ';';
        return out;
    }

    void ModSourceDock::Block::buildTabs()
    {
        tabs_.clear();

        for (int i = 0; i < (int) family_.members.size(); ++i)
        {
            const std::string& source = family_.members[(size_t) i];
            auto* tab = new MemberTab (source, tabLabel (source, i), family_.colour);

            tab->onPick = [this] (const std::string& picked)
            {
                for (int j = 0; j < (int) family_.members.size(); ++j)
                    if (family_.members[(size_t) j] == picked)
                    {
                        setSelected (j);
                        return;
                    }
            };

            tab->onDragChanged = [this] (const std::string& source)
            {
                if (onDragChanged != nullptr)
                    onDragChanged (source);
            };

            addAndMakeVisible (*tab);
            tabs_.add (tab);
        }

        if (! family_.members.empty())
            selected_ = juce::jlimit (0, (int) family_.members.size() - 1, selected_);

        // Open on a member the block can actually show something for. One of the
        // random sources is the bare "random" - everything at once, which has no
        // parameters of its own - and a block that opened on it would look broken
        // rather than look like it was showing the global source. It is still
        // there, one tab to the left, for the reader who wants it.
        if (! family_.members.empty()
            && dockLayoutFor (family_.members[(size_t) selected_]).empty())
            for (int i = 0; i < (int) family_.members.size(); ++i)
                if (! dockLayoutFor (family_.members[(size_t) i]).empty())
                {
                    selected_ = i;
                    break;
                }

        for (int i = 0; i < tabs_.size(); ++i)
            tabs_[i]->setSelected (i == selected_);

        buildDetail();
    }

    void ModSourceDock::Block::setSelected (int index)
    {
        if (family_.members.empty())
            return;

        const int wanted = juce::jlimit (0, (int) family_.members.size() - 1, index);
        if (wanted == selected_)
            return;

        selected_ = wanted;
        for (int i = 0; i < tabs_.size(); ++i)
            tabs_[i]->setSelected (i == selected_);

        buildDetail();
        resized();
        repaint();

        if (onSelectionChanged != nullptr)
            onSelectionChanged();
    }

    void ModSourceDock::Block::buildDetail()
    {
        curve_.reset();
        panels_.clear();
        mainTier_ = false;
        mainRows_ = 0;
        dimRows_ = 0;

        const std::string source = selectedSource();
        if (source.empty())
        {
            resized();
            repaint();
            return;
        }

        const juce::String kind (moddrag::familyOf (source));
        const int index = sourceIndex (source);

        // The curve. Only the LFO's is editable, and an envelope is not a
        // special case that was skipped: its shape is its six times and three
        // powers, all of which are knobs underneath it, which is why vital draws
        // no envelope curve in its own envelope panel either. What is left is
        // still worth the space - it is the only place those six numbers are
        // added up into a shape you can look at.
        if (! osui::viewsDisabled())
        {
            if (kind == "LFO" && index > 0)
                curve_ = std::make_unique<LfoCurveEditor> (proc_, index);
            else if (kind == "ENV" && index > 0)
                curve_ = std::make_unique<EnvCurveView> (proc_, index);
            else if (kind == "RND" && index > 0)
                curve_ = std::make_unique<RandomShapeView> (proc_, index);
            else
                curve_ = std::make_unique<PerfGlyphView> (proc_, source,
                                                          moddrag::sourceLabel (source));
        }

        if (curve_ != nullptr)
        {
            curve_->setCaptionVisible (false);
            addAndMakeVisible (*curve_);
        }

        const Layout layout = dockLayoutFor (source);
        if (layout.empty())
        {
            resized();
            repaint();
            return;
        }

        const Accent accent = osui::accentForName (source);

        // The main tier is the continuous controls. A block's cell is 56px across
        // and a dropdown in one shows the first letter of whatever it contains -
        // measured: "Tempo" comes out as "T..." - so a choice or a switch in the
        // main row spends a cell to say nothing. They go in the dim band with the
        // secondary parameters, and that reads as a rule rather than as a loss:
        // the dials are the things you turn, and the modes decide what the dials
        // mean, so they sit together underneath them.
        auto isContinuous = [] (const std::string& name)
        {
            const auto* d = detailsFor (name);
            return d != nullptr && ! isChoice (*d) && ! isSwitch (*d);
        };

        const Layout main = splitSourceTier (source, kind, layout, true, isContinuous);
        const Layout rest = splitSourceTier (source, kind, layout, false);

        // fitColumns is off and an explicit column count is supplied instead. The
        // block's width is fixed at a third of the dock, so there is nothing for
        // the panel's "pick the count that keeps a cell readable" search to
        // decide - and it would decide against this layout, spending a row of a
        // two-row band to reach six columns of 56px.
        auto addTier = [&] (const Layout& tier, bool dim)
        {
            if (tier.empty() || tier.front().params.empty())
                return;

            auto* panel = new ParamPanel (proc_, juce::String(), tier, accent,
                                          std::string(), osui::kDockMainColumns,
                                          false, false, dim);
            panel->setShowInMatrixHandler (matrixHandler_);
            panel->setDimmed (dim);
            addAndMakeVisible (*panel);
            panels_.add (panel);
        };

        const int mainCount = main.empty() ? 0 : (int) main.front().params.size();
        const int dimCount  = rest.empty() ? 0 : (int) rest.front().params.size();

        addTier (main, false);
        mainTier_ = mainCount > 0;
        mainRows_ = mainTier_ ? juce::jmax (1, tierRows (mainCount, osui::kDockMainColumns)) : 0;

        addTier (rest, true);
        dimRows_ = tierRows (dimCount, osui::kDockDimColumns);
        dimRows_ = juce::jmin (dimRows_, 2);   // a third row is a band, not a tier

        resized();
        repaint();
    }

    void ModSourceDock::Block::syncFromEngine()
    {
        if (curve_ != nullptr)
            curve_->syncFromEngine();

        for (auto* panel : panels_)
            panel->syncFromEngine();
    }

    void ModSourceDock::Block::setDropHintVisible (bool on)
    {
        for (auto* panel : panels_)
            panel->setDropHintVisible (on);
    }

    void ModSourceDock::Block::setShowInMatrixHandler (std::function<void()> fn)
    {
        matrixHandler_ = fn;
        for (auto* panel : panels_)
            panel->setShowInMatrixHandler (fn);
    }

    void ModSourceDock::Block::resized()
    {
        auto r = getLocalBounds().reduced (3, osui::metrics::kDockBlockPad);

        titleArea_ = r.removeFromTop (osui::metrics::kDockBlockTitleH);
        tabArea_   = r.removeFromTop (osui::metrics::kDockBlockTabH);
        r.removeFromTop (osui::metrics::kDockBlockTabGap);

        const int tabCount = tabs_.size();
        if (tabCount > 0)
        {
            const int gaps = osui::metrics::kDockBlockTabGap * (tabCount - 1);
            const int share = juce::jmax (14, (tabArea_.getWidth() - gaps) / tabCount);
            int x = tabArea_.getX()
                  + juce::jmax (0, (tabArea_.getWidth() - (share * tabCount + gaps)) / 2);

            for (auto* tab : tabs_)
            {
                tab->setBounds (x, tabArea_.getY(), share, tabArea_.getHeight());
                x += share + osui::metrics::kDockBlockTabGap;
            }
        }

        // Laid out from the bottom, so the knobs keep the height they were sized
        // for and the curve takes whatever is left of the block. A curve that
        // loses ten pixels is still a curve; a knob cell that loses ten is a dial
        // with its caption cut off, which is the failure this editor has produced
        // twice already.
        mainArea_ = dimArea_ = juce::Rectangle<int>();

        if (dimRows_ > 0)
        {
            dimArea_ = r.removeFromBottom (dimRows_ * osui::metrics::kDockBlockDimH);
            r.removeFromBottom (osui::metrics::kDockDimGap);
        }

        if (mainRows_ > 0)
        {
            mainArea_ = r.removeFromBottom (mainRows_ * osui::metrics::kDockBlockMainH);
            r.removeFromBottom (osui::metrics::kDockBlockGap);
        }

        curveArea_ = r;

        if (curve_ != nullptr)
        {
            // Below about 24px a curve is a band with a line through it, and the
            // knobs are the better use of the space.
            curve_->setVisible (curveArea_.getHeight() > 24);
            curve_->setBounds (curveArea_);
        }

        for (int i = 0; i < panels_.size(); ++i)
        {
            const bool dim = mainTier_ ? i > 0 : true;
            const auto area = dim ? dimArea_ : mainArea_;
            panels_[i]->setVisible (! area.isEmpty());
            panels_[i]->setBounds (area);
        }
    }

    void ModSourceDock::Block::paint (juce::Graphics& g)
    {
        auto full = getLocalBounds().toFloat().reduced (0.5f);

        g.setColour (osui::kWidgetBg.darker (0.22f));
        g.fillRoundedRectangle (full, 5.0f);
        g.setColour (family_.colour.withAlpha (0.28f));
        g.drawRoundedRectangle (full, 5.0f, 1.0f);

        // Left: which family this is. Right: which member of it is on screen, in
        // full - the tab strip is numbers, and a number is only unambiguous once
        // something says what it is a number of.
        g.setColour (family_.colour);
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (familyCaption (family_.title), titleArea_.withTrimmedLeft (3),
                    juce::Justification::centredLeft, false);

        const std::string source = selectedSource();
        if (! source.empty())
        {
            g.setColour (osui::kBodyText.withAlpha (0.62f));
            g.setFont (osui::labelFont (9.0f));
            g.drawText (moddrag::sourceLabel (source), titleArea_.withTrimmedRight (3),
                        juce::Justification::centredRight, false);
        }
    }

    // ---- ModSourceDock ----------------------------------------------------

    ModSourceDock::ModSourceDock (OpenSynthAudioProcessor& proc) : proc_ (proc)
    {
        buildFamilies();
        openMemberFromEnvironment();
        refreshBadges();
        startTimerHz (4);              // slow poll: only the connection badges move
    }

    // Start on a member, for anything that cannot click a tab.
    //
    // Opening the member beforehand is what keeps a test aimed at the curve from
    // first having to press a juce::Button, which a posted message is a poor way
    // to do: the button only fires if it believes the pointer is over it at the
    // moment of release, and the first press after a window appears can be
    // dropped outright - measured, not assumed. The same escape hatch as
    // OPEN_SYNTH_TAB, and for the same reason: a state you cannot reliably get
    // into by clicking is a state that should be reachable by asking.
    //
    // "LFO" takes the family's first member and "LFO 3" its third, because the
    // three blocks are all up at once now: what a test still needs to ask for is
    // which member of a family is on screen, not which family.
    void ModSourceDock::openMemberFromEnvironment()
    {
        const auto want = juce::SystemStats::getEnvironmentVariable ("OPEN_SYNTH_DOCK", "").trim();
        if (want.isEmpty())
            return;

        const juce::String family = want.upToFirstOccurrenceOf (" ", false, false).trim().toUpperCase();
        const int member = want.fromFirstOccurrenceOf (" ", false, false).trim().getIntValue();

        for (int i = 0; i < (int) families_.size(); ++i)
            if (families_[(size_t) i].title == family)
            {
                showing_ = i;
                if (member > 0)
                    for (auto* block : blocks_)
                        if (block->familyTitle() == family)
                            block->setSelected (member - 1);

                dumpedLayout_ = false;
                return;
            }

        moddrag::trace ("dock        OPEN_SYNTH_DOCK=" + want + " matches no family");
    }

    ModSourceDock::~ModSourceDock()
    {
        stopTimer();
    }

    void ModSourceDock::timerCallback()
    {
        refreshBadges();

        // Once, on the first tick after the window is on screen: the blocks are
        // laid out before they have a screen position, and this is the earliest
        // point at which their real rectangles are known. A test that has to click
        // a tab can then read them instead of re-deriving the layout - which is
        // how the first attempt at this managed to miss every time.
        //
        // Re-dump when the curve moves, not only when the member changes. A power
        // handle sits on the rendered curve, so the rectangle published for it
        // goes stale the moment the shape changes - and a reader aiming at the
        // old one presses empty space, which reads as a broken control rather
        // than as a stale reading.
        //
        // And re-dump when the dock itself moves, for the same reason and at the
        // same moment: the dump names the frame it was measured in, and a reader
        // converts through that frame. A window that moved afterwards leaves
        // every published rectangle describing where a control used to be, which
        // is worse than publishing nothing - the click lands on a real control,
        // just not the one that was aimed at.
        //
        // And when the selected member of any block changes. The dump describes
        // a layout, and switching a member is a layout change: a different tab
        // carries SELECTED and the panels underneath have been rebuilt for a
        // different source. None of that has to move the LFO curve - switching
        // ENV 1 to ENV 2 leaves it exactly where it was - so the selection is
        // checked in its own right rather than hoped to come along with it.
        const auto selection = selectedMembers();
        if (dumpedLayout_ && moddrag::traceEnabled() && isShowing())
        {
            if (getScreenBounds().getPosition() != dumpedPos_ || selection != dumpedMembers_)
                dumpedLayout_ = false;

            if (LfoCurveEditor* curve = lfoCurve())
                if (curve->engineRenderCount() != dumpedRenderCount_)
                    dumpedLayout_ = false;
        }

        if (! dumpedLayout_ && moddrag::traceEnabled() && isShowing() && ! blocks_.isEmpty())
        {
            dumpedLayout_ = true;
            dumpedPos_ = getScreenBounds().getPosition();
            dumpedMembers_ = selection;
            moddrag::trace ("dock        screen " + getScreenBounds().toString()
                            + "  families " + juce::String ((int) families_.size())
                            + "  showing " + juce::String (showing_));
            // The frame every rectangle below is expressed in. A window can move
            // between the dump and whatever reads it - Windows re-places a
            // freshly shown window, and the standalone restores a remembered
            // position - so the dump says where its own origin was and a reader
            // converts with the difference instead of assuming it is still there.
            // Without this a test aims at where the dock used to be, and the miss
            // looks like a broken control rather than a stale reading.
            if (auto* top = getTopLevelComponent())
                moddrag::trace ("window      screen " + top->getScreenBounds().toString());

            for (int i = 0; i < blocks_.size(); ++i)
            {
                auto* block = blocks_[i];

                // The whole block, so a reader can check that a tab or a knob row
                // is inside it rather than only that it was published. `rail`
                // below is the title strip, which is a different rectangle: it is
                // where the family is named, and where a reader aims to say
                // "the envelopes".
                moddrag::trace ("block       " + block->familyTitle() + "  screen "
                                + block->getScreenBounds().toString());

                // The block's title strip stands in for the rail button a family
                // used to have: it is where the family is named, and a reader who
                // wants to say "the envelopes" aims at it.
                moddrag::trace ("rail " + block->familyTitle() + "  screen "
                                + block->titleScreenBounds().toString()
                                + (i == showing_ ? "  SELECTED" : ""));

                // `tab` carries its family as well as its label, and that is not
                // decoration: the labels are member numbers, every family has a
                // 1, and a reader that wants to click "the third envelope" would
                // otherwise have to guess the family back out of the source name.
                for (auto* tab : block->tabs())
                    moddrag::trace ("tab         " + block->familyTitle() + " "
                                    + tab->labelText() + "  screen "
                                    + tab->getScreenBounds().toString()
                                    + "  src " + juce::String (tab->source())
                                    + (tab->isSelected() ? "  SELECTED" : ""));

                // Named by family as well as by row: three blocks publish a
                // "group 0", so the row number alone does not say whose it is.
                for (int p = 0; p < block->panelCount(); ++p)
                    moddrag::trace ("detail      " + block->familyTitle() + " group "
                                    + juce::String (p) + "  screen "
                                    + block->panelScreenBounds (p).toString());
            }

            // The chips are what a modulation drag starts from, and they keep the
            // name they had when they were the dock's grid: `chip`, so the drag
            // test finds the same thing it always did. They are not tabs and do
            // not select anything, which is why they are not published as tabs.
            for (auto* chip : chips_)
                moddrag::trace ("chip        " + chip->labelText() + "  screen "
                                + chip->getScreenBounds().toString()
                                + "  src " + juce::String (chip->source())
                                + (chip->count() > 0 ? "  USED" : ""));

            // The curve editor owns the handles inside the plot, so it publishes
            // them rather than leaving a test to derive the mapping from the plot
            // rectangle - the handles sit on the current shape, and the shape is
            // the engine's. Same reason the tabs are dumped at all.
            if (LfoCurveEditor* curve = lfoCurve())
            {
                curve->dumpHandles();
                // Remember which render these rectangles describe, so the tick
                // above can tell when they stop describing anything.
                dumpedRenderCount_ = curve->engineRenderCount();
            }
            else
            {
                dumpedRenderCount_ = -1;
            }
        }
    }

    void ModSourceDock::syncFromEngine()
    {
        for (auto* block : blocks_)
            block->syncFromEngine();

        for (auto* chip : chips_)
            chip->syncKnob();
    }

    void ModSourceDock::setDropHintVisible (bool on)
    {
        for (auto* block : blocks_)
            block->setDropHintVisible (on);
    }

    void ModSourceDock::setShowInMatrixHandler (std::function<void()> fn)
    {
        matrixHandler_ = fn;
        for (auto* block : blocks_)
            block->setShowInMatrixHandler (fn);
    }

    void ModSourceDock::buildFamilies()
    {
        auto names = proc_.modulationSources();
        if (names == builtFrom_)
            return;

        builtFrom_ = names;

        // The engine hands these back alphabetically, which would interleave the
        // LFOs with "lift" and put every performance control above the envelopes.
        // Group first, then emit in the order a player reaches for.
        std::vector<Family> found;
        for (const auto& name : names)
        {
            const juce::String title (moddrag::familyOf (name));
            Family* family = nullptr;
            for (auto& candidate : found)
                if (candidate.title == title)
                {
                    family = &candidate;
                    break;
                }

            if (family == nullptr)
            {
                found.push_back ({ title, moddrag::colourForSource (name), {} });
                family = &found.back();
            }

            family->members.push_back (name);
        }

        auto ordered = [&found] (const char* const* order, int count)
        {
            std::vector<Family> out;
            for (int i = 0; i < count; ++i)
                for (const auto& family : found)
                    if (family.title == juce::String (order[i]))
                        out.push_back (family);
            return out;
        };

        families_.clear();
        for (const auto& family : ordered (kBlockOrder, 3))
            families_.push_back (family);
        for (const auto& family : ordered (kChipOrder, 2))
            families_.push_back (family);

        // Anything the engine grew that this file has never heard of still gets a
        // chip rather than being dropped on the floor.
        for (const auto& family : found)
        {
            bool known = false;
            for (const char* wanted : kBlockOrder)
                if (family.title == juce::String (wanted))
                    known = true;
            for (const char* wanted : kChipOrder)
                if (family.title == juce::String (wanted))
                    known = true;

            if (! known)
                families_.push_back (family);
        }

        auto isBlockFamily = [] (const juce::String& title)
        {
            for (const char* wanted : kBlockOrder)
                if (title == juce::String (wanted))
                    return true;
            return false;
        };

        blocks_.clear();
        chips_.clear();

        for (const auto& family : families_)
        {
            if (isBlockFamily (family.title))
            {
                auto* block = new Block (proc_, family);
                block->setShowInMatrixHandler (matrixHandler_);
                block->onDragChanged = [this] (const std::string& source)
                {
                    if (onDragSource != nullptr)
                        onDragSource (source);
                };
                // A tab click changes which curve is published, so the dump's
                // rectangles stop describing anything and it has to be reissued.
                block->onSelectionChanged = [this] { dumpedLayout_ = false; };
                addAndMakeVisible (*block);
                blocks_.add (block);
                continue;
            }

            for (const auto& name : family.members)
            {
                const bool macro = moddrag::familyOf (name) == "MACRO";
                auto* chip = new FamilyChip (proc_, name, moddrag::chipLabel (name),
                                             family.colour, macro);
                chip->onDragChanged = [this] (const std::string& source)
                {
                    if (onDragSource != nullptr)
                        onDragSource (source);
                };
                addAndMakeVisible (*chip);
                chips_.add (chip);
            }
        }

        if (showing_ >= (int) families_.size())
            showing_ = 0;

        dumpedLayout_ = false;
        resized();
        repaint();
    }

    void ModSourceDock::refreshBadges()
    {
        std::map<std::string, int> counts;
        for (const auto& link : proc_.modulationLinks())
            if (! link.bypassed)
                ++counts[link.source];

        auto countFor = [&counts] (const std::string& source)
        {
            const auto it = counts.find (source);
            return it == counts.end() ? 0 : it->second;
        };

        for (auto* block : blocks_)
            for (auto* tab : block->tabs())
                tab->setCount (countFor (tab->source()));

        for (auto* chip : chips_)
            chip->setCount (countFor (chip->source()));
    }

    void ModSourceDock::layoutBlocks (juce::Rectangle<int> area)
    {
        const int n = blocks_.size();
        if (n <= 0)
            return;

        const int gaps = osui::metrics::kDockGap * (n - 1);
        const int width = juce::jmax (140, (area.getWidth() - gaps) / n);
        int x = area.getX() + juce::jmax (0, (area.getWidth() - (width * n + gaps)) / 2);

        for (auto* block : blocks_)
        {
            block->setBounds (x, area.getY(), width, area.getHeight());
            x += width + osui::metrics::kDockGap;
        }
    }

    void ModSourceDock::layoutChips (juce::Rectangle<int> area)
    {
        const int n = chips_.size();
        if (n <= 0)
            return;

        // A macro carries its own knob, so it needs about twice the width of a
        // chip that is only a name - and the name is needed either way, because a
        // knob with no caption is a knob you cannot identify.
        int macros = 0;
        for (auto* chip : chips_)
            if (moddrag::familyOf (chip->source()) == "MACRO")
                ++macros;

        const int gaps = osui::metrics::kDockChipGap * (n - 1);
        const int usable = juce::jmax (0, area.getWidth() - gaps);
        const int units = macros * 2 + (n - macros);
        const int unit = units > 0 ? usable / units : 0;
        const int wide = juce::jlimit (72, 132, unit * 2);
        const int narrow = juce::jmin (wide, juce::jmax (44, unit));

        // Measured first so the strip can be centred. Thirteen chips pinned to
        // the left of a 1048px band reads as a mistake; a row that fills it is
        // what "explicitly listed" is supposed to look like.
        int total = gaps;
        for (auto* chip : chips_)
            total += moddrag::familyOf (chip->source()) == "MACRO" ? wide : narrow;

        int x = area.getX() + juce::jmax (0, (area.getWidth() - total) / 2);
        for (auto* chip : chips_)
        {
            const int width = moddrag::familyOf (chip->source()) == "MACRO" ? wide : narrow;
            chip->setBounds (x, area.getY(), width, area.getHeight());
            x += width + osui::metrics::kDockChipGap;
        }
    }

    void ModSourceDock::resized()
    {
        auto r = getLocalBounds().reduced (osui::metrics::kDockPad, osui::metrics::kDockBlockPad);
        r.removeFromTop (osui::metrics::kDockHeaderH);

        // The chip strip comes off the bottom first, because it is one fixed row
        // and the blocks are the part that has to fit in what is left.
        auto chipArea = r.removeFromBottom (osui::metrics::kDockChipH);
        if (! chips_.isEmpty())
            r.removeFromBottom (osui::metrics::kDockBlockGap);

        layoutBlocks (r);
        layoutChips (chipArea);
    }

    void ModSourceDock::paint (juce::Graphics& g)
    {
        g.fillAll (osui::kWidgetBg.darker (0.35f));

        // A hairline along the top, so the dock reads as a rail the pages sit on
        // rather than as the last band of the page above it.
        g.setColour (osui::kBody.withAlpha (0.4f));
        g.fillRect (0, 0, getWidth(), 1);

        auto header = getLocalBounds().reduced (osui::metrics::kDockPad, 0)
                                     .removeFromTop (osui::metrics::kDockHeaderH);
        g.setColour (osui::kBodyText.withAlpha (0.7f));
        g.setFont (osui::labelFont (9.0f));
        g.drawText ("MOD SOURCES", header, juce::Justification::centredLeft, false);

        g.setColour (osui::kBodyText.withAlpha (0.45f));
        g.drawText ("click a tab to edit that member   -   drag any chip onto a control",
                    header, juce::Justification::centredRight, false);
    }
}

// ============================================================================
//  OpenSynthEditor
// ============================================================================
OpenSynthEditor::OpenSynthEditor (OpenSynthAudioProcessor& proc)
    : juce::AudioProcessorEditor (&proc),
      proc_ (proc),
      bar_ (proc),
      dock_ (proc),
      keyboard_ (*proc.engine().getKeyboardState(),
                 juce::MidiKeyboardComponent::horizontalKeyboard)
{
    jassert (proc.engine().getKeyboardState() != nullptr);
    setLookAndFeel (&laf_);

    addAndMakeVisible (bar_);
    bar_.onImport = [this] { chooseAndImport(); };
    bar_.onReport = [this] { openReport(); };

    // The report is a child of this editor and is added invisible, so it costs
    // nothing until it is asked for and can never outlive the window it is
    // drawn in.
    reportPanel_ = std::make_unique<osui::ImportReportPanel>();
    reportPanel_->onClose = [this] { closeReport(); };
    // Flipping the preference in the panel has to move the badge straight away,
    // rather than at the next import.
    reportPanel_->onSettingsChanged = [this] { bar_.refresh(); };
    addChildComponent (*reportPanel_);

    // The dock sits along the bottom of the window, outside the tabs, not above
    // the pages. Dragging a source onto a control is the gesture the whole
    // editor is arranged around, so the things you drag have to stay reachable
    // while the thing you drag onto goes past on one of the four pages.
    //
    // It is a dock and not a strip down the side because a modulator has two
    // useful facts - the curve it produces and the numbers that shape it - and
    // 88px of width could hold neither. Across the bottom there is room for
    // both, and the pages lose height instead of width; a page can scroll,
    // and a wavetable that is 200px narrower cannot be read at all.
    //
    // There is still no standing strip for the effects. There used to be - nine
    // cells of on/off and dry/wet under the toolbar - and it was the wrong shape
    // for the job: every one of those controls already sits on the FX page in
    // its own panel header and MIX group.
    addAndMakeVisible (dock_);
    dock_.onDragSource = [this] (const std::string& source)
    {
        if (source.empty())
            setDropHintVisible (false);
        else
            setDropHintVisible (true);
    };

    tabs_.setTabBarDepth (osui::metrics::kTabHeight);    tabs_.setOutline (0);
    tabs_.setColour (juce::TabbedComponent::backgroundColourId, osui::kPageBg);
    tabs_.setColour (juce::TabbedComponent::outlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (tabs_);

    // The engine owns the keyboard state and processKeyboardEvents() turns it
    // into notes, so this component makes sound without going through the host.
    keyboard_.setColour (juce::MidiKeyboardComponent::whiteNoteColourId,       juce::Colour (0xffe6e9ea));
    keyboard_.setColour (juce::MidiKeyboardComponent::blackNoteColourId,       juce::Colour (0xff171a1d));
    keyboard_.setColour (juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colour (0xff2c3033));
    keyboard_.setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId,
                         osui::kAccentOsc.base.withAlpha (0.30f));
    keyboard_.setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId,
                         osui::kAccentOsc.base.withAlpha (0.75f));
    keyboard_.setColour (juce::MidiKeyboardComponent::textLabelColourId,       juce::Colour (0xff5a6066));
    keyboard_.setKeyWidth (23.0f);
    keyboard_.setLowestVisibleKey (36);            // C2, where most patches sit
    addAndMakeVisible (keyboard_);

    buildPages();

    // Installed once the pages exist, because it is applied to the cells that
    // are already there. The matrix is a tab like any other, so the callback
    // names it rather than indexing it.
    setShowInMatrixHandler ([this] { showPage ("MATRIX"); });

    // OPEN_SYNTH_TAB=ENV opens straight to that page. Useful when checking a
    // layout, and for anyone who always wants to land on the same tab.
    if (const char* wanted = std::getenv ("OPEN_SYNTH_TAB"))
    {
        const auto names = tabs_.getTabbedButtonBar().getTabNames();
        for (int i = 0; i < names.size(); ++i)
            if (names[i].equalsIgnoreCase (wanted))
                tabs_.setCurrentTabIndex (i);
    }

    setSize (osui::metrics::kWidth, osui::metrics::kHeight);
    autoReport_ = std::getenv ("OPEN_SYNTH_REPORT") != nullptr;
    startTimerHz (20);
}

OpenSynthEditor::~OpenSynthEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void OpenSynthEditor::buildPages()
{
    std::set<std::string> claimed;

    // Adds a panel and remembers which parameters it took, so the catch-all
    // group at the end can find whatever nothing else claimed.
    auto addPanel = [&claimed] (osui::ParamPage& page, const juce::String& title,
                                const osui::Layout& layout, osui::Accent accent,
                                const std::string& onParam = std::string()) -> osui::ParamPanel&
    {
        auto& panel = page.addPanel (title, layout, accent, onParam);
        for (const auto& group : layout)
            for (const auto& name : group.params)
                claimed.insert (name);
        if (! onParam.empty())
            claimed.insert (onParam);
        return panel;
    };

    auto addPage = [this] (const juce::String& name, osui::ParamPage* page, int gridColumns)
    {
        page->setGridColumns (gridColumns);
        tabs_.addTab (name, osui::kPageBg, page, true);
        pages_.push_back (page);
    };

    auto addModulePage = [this] (const juce::String& name, osui::ModulePage* page)
    {
        tabs_.addTab (name, osui::kPageBg, page, true);
        modulePages_.push_back (page);
    };

    auto claim = [&claimed] (const osui::Layout& layout)
    {
        for (const auto& group : layout)
            for (const auto& name : group.params)
                claimed.insert (name);
    };

    // The dock owns every modulator's parameters, and one of them is on screen
    // at a time. They are reachable - the dock has a tile for each, and clicking
    // it brings its knobs up - so the catch-all group on the last page must not
    // offer a second, always-visible copy of all seventy of them.
    for (const auto& source : proc_.modulationSources())
        claim (osui::dockLayoutFor (source));

    // ---- OSC ---------------------------------------------------------------
    //  All four pictures stay on screen; the knobs take turns underneath them.
    //  The alternative was tried and measured: four panels of twenty-nine
    //  parameters each, sharing one page, put 25px in a knob cell - and a knob
    //  cell spends that much on its caption and readout before the dial gets
    //  anything, which is why the old oscillator page drew no dials at all.
    {
        auto* page = new osui::ModulePage (proc_);

        for (int i = 1; i <= 3; ++i)
        {
            const auto n = std::to_string (i);
            auto layout = osui::oscLayout (i);
            std::unique_ptr<osui::EngineView> view;
            if (! osui::viewsDisabled())
                view = std::make_unique<osui::WaveView> (proc_, i);

            // Scrubbing the picture is how Serum and Vital move the wave frame,
            // so the visible wavetable doubles as the wave-frame control.
            page->addModule ("OSC " + juce::String (i), layout, osui::kAccentOsc,
                             "osc_" + n + "_on", std::move (view));
            claim (layout);
        }

        {
            // The noise layer names an external sample, so show which one loaded
            // and its shape - otherwise a missing reference is silent with no
            // explanation.
            auto layout = osui::sampleLayout();
            std::unique_ptr<osui::EngineView> view;
            if (! osui::viewsDisabled())
                view = std::make_unique<osui::SampleView> (proc_);
            page->addModule ("SAMPLE", layout, osui::kAccentOsc, "sample_on", std::move (view));
            claim (layout);
        }

        addModulePage ("OSC", page);
    }

    // ---- FILTER ------------------------------------------------------------
    {
        auto* page = new osui::ModulePage (proc_);

        for (int i = 1; i <= 2; ++i)
        {
            const auto n = std::to_string (i);
            auto layout = osui::filterLayout ("filter_" + n + "_");
            std::unique_ptr<osui::EngineView> view;
            if (! osui::viewsDisabled())
                view = std::make_unique<osui::FilterResponseView> (proc_, i);

            page->addModule ("FILTER " + juce::String (i), layout, osui::kAccentFilter,
                             "filter_" + n + "_on", std::move (view));
            claim (layout);
        }

        {
            // The post-filter effect has no response of its own to draw: it is
            // the two filters above it, chained, with an extra control or two.
            // It also has no serial input - only filters 1 and 2 can be fed from
            // each other - so it asks for the shorter layout rather than naming
            // a control this build never creates.
            auto layout = osui::filterLayout ("filter_fx_", false);
            page->addModule ("FILTER FX", layout, osui::kAccentFilter, "filter_fx_on", nullptr);
            claim (layout);
        }

        addModulePage ("FILTER", page);
    }

    // ---- FX ----------------------------------------------------------------
    //  Nine effects behind one small tab strip, so each gets the page's full
    //  width. Five across was the old shape and it made every panel narrow
    //  enough that the groups wanting five cells had less width per cell than
    //  a knob needs.
    {
        auto* page = new osui::ModulePage (proc_);
        struct Fx { const char* title; const char* prefix; osui::Layout layout;
                    osui::Accent accent; };
        const Fx effects[] = {
            { "DISTORTION", "distortion_", osui::distortionLayout(), osui::kAccentDistort },
            { "CHORUS",     "chorus_",     osui::chorusLayout(),     osui::kAccentFx      },
            { "FLANGER",    "flanger_",    osui::flangerLayout(),    osui::kAccentFx      },
            { "PHASER",     "phaser_",     osui::phaserLayout(),     osui::kAccentFx      },
            { "COMPRESSOR", "compressor_", osui::compressorLayout(), osui::kAccentComp    },
            { "EQUALIZER",  "eq_",         osui::equalizerLayout(),  osui::kAccentEq      },
            { "DELAY",      "delay_",      osui::delayLayout(),      osui::kAccentDelay   },
            { "REVERB",     "reverb_",     osui::reverbLayout(),     osui::kAccentReverb  },
            { "SHIFT",      "frequency_shifter_", osui::frequencyShifterLayout(),
              osui::kAccentFx },
        };

        for (const auto& fx : effects)
        {
            page->addModule (fx.title, fx.layout, fx.accent, std::string (fx.prefix) + "on", nullptr);
            claim (fx.layout);
        }

        addModulePage ("FX", page);
    }

    // ---- MODULATION MATRIX -------------------------------------------------
    {
        matrixPage_ = new osui::MatrixPage (proc_);
        tabs_.addTab ("MATRIX", osui::kPageBg, matrixPage_, true);
        for (const auto& kv : proc_.engine().getControls())
            if (kv.first.compare (0, 11, "modulation_") == 0)
                claimed.insert (kv.first);
    }

    // ---- VOICE + everything else -------------------------------------------
    //  The macros are the dock's now, so they are not repeated here. Everything
    //  else that is not a source or an effect lives on this page, including the
    //  catch-all group that guarantees the editor cannot silently lose a
    //  parameter when the engine gains one.
    {
        auto* page = new osui::ParamPage (proc_);
        addPanel (*page, "VOICE",      osui::voiceLayout(),      osui::kAccentVoice);
        addPanel (*page, "PORTAMENTO", osui::portamentoLayout(), osui::kAccentVoice);
        addPanel (*page, "WHEELS",     osui::wheelsLayout(),     osui::kAccentVoice);
        addPanel (*page, "GLOBAL",     osui::globalLayout(),     osui::kAccentVoice);
        // the wavetable view switches, moved off the oscillator panels
        addPanel (*page, "DISPLAY",    osui::displayLayout(),    osui::kAccentVoice);

        std::vector<std::string> leftover;
        for (const auto& kv : proc_.engine().getControls())
            if (claimed.count (kv.first) == 0)
                leftover.push_back (kv.first);

        if (! leftover.empty())
        {
            osui::Layout more;
            more.push_back ({ "MORE", leftover, 0 });
            addPanel (*page, "MORE", more, osui::kAccentVoice);
        }

        addPage ("VOICE", page, 3);
    }
}

void OpenSynthEditor::timerCallback()
{
    for (auto* p : pages_)
        p->syncFromEngine();

    for (auto* p : modulePages_)
        p->syncFromEngine();

    dock_.syncFromEngine();

    if (matrixPage_ != nullptr)
        matrixPage_->syncFromEngine();

    bar_.refresh();

    // The import that wrote the report may have come from anywhere - the
    // button, a dropped file, or the control port - so the trigger is the
    // report changing, not any one of those paths.
    if (autoReport_ && bar_.reportTotal() > 0 && bar_.reportStamp() != lastReportStamp_)
    {
        lastReportStamp_ = bar_.reportStamp();
        openReport();
    }
}

void OpenSynthEditor::resized()
{
    auto r = getLocalBounds();
    bar_.setBounds (r.removeFromTop (osui::metrics::kBarHeight));
    keyboard_.setBounds (r.removeFromBottom (osui::metrics::kKeyboardHeight));

    // The dock sits between the pages and the keyboard. Above the keyboard
    // rather than below it because it is part of the instrument, not part of
    // the input: everything that is edited is above the keys, and the keys are
    // the one strip that never has anything under it.
    dock_.setBounds (r.removeFromBottom (osui::metrics::kDockHeight));

    tabs_.setBounds (r);

    // Full window, including the bar and the keyboard: the report is about this
    // preset, and leaving half the editor live underneath it invites edits to a
    // patch the user is being told is incomplete.
    if (reportPanel_ != nullptr)
        reportPanel_->setBounds (getLocalBounds());
}

// ---- modulation drag, seen from the container ------------------------------
// These two brackets are what makes the drop targets legible before the user has
// picked one: for the length of a drag, every control that could take the source
// wears an outline. Doing it here rather than in the source chip means it also
// covers a drag that ends outside the window, which is where a dropped gesture
// most often dies.
void OpenSynthEditor::dragOperationStarted (const juce::DragAndDropTarget::SourceDetails& details)
{
    osui::moddrag::trace ("dragStart   " + osui::moddrag::sourceIn (details.description));

    if (osui::moddrag::sourceIn (details.description).isNotEmpty())
        setDropHintVisible (true);
}

void OpenSynthEditor::dragOperationEnded (const juce::DragAndDropTarget::SourceDetails& details)
{
    osui::moddrag::trace ("dragEnd     " + osui::moddrag::sourceIn (details.description));
    juce::ignoreUnused (details);
    setDropHintVisible (false);
}

void OpenSynthEditor::setDropHintVisible (bool on)
{
    for (auto* page : pages_)
        page->setDropHintVisible (on);

    for (auto* page : modulePages_)
        page->setDropHintVisible (on);

    // The dock's own knobs take drops too, and it is the one place where the
    // source and the destination are on screen together.
    dock_.setDropHintVisible (on);
}

void OpenSynthEditor::setShowInMatrixHandler (std::function<void()> fn)
{
    for (auto* page : pages_)
        page->setShowInMatrixHandler (fn);

    for (auto* page : modulePages_)
        page->setShowInMatrixHandler (fn);

    dock_.setShowInMatrixHandler (fn);
}

void OpenSynthEditor::showPage (const juce::String& name)
{
    const auto names = tabs_.getTabbedButtonBar().getTabNames();
    for (int i = 0; i < names.size(); ++i)
    {
        if (names[i].equalsIgnoreCase (name))
        {
            tabs_.setCurrentTabIndex (i);
            return;
        }
    }
}

void OpenSynthEditor::openReport()
{
    if (reportPanel_ == nullptr)
        return;

    reportPanel_->refreshSettings();
    reportPanel_->setReport (importreport::build (proc_.lastImportNotes,
                                                  proc_.lastImportDropped,
                                                  proc_.lastImportMissing),
                             proc_.engine().getPresetName());
    reportPanel_->setVisible (true);
    reportPanel_->toFront (true);
    repaint();
}

void OpenSynthEditor::closeReport()
{
    if (reportPanel_ == nullptr)
        return;

    reportPanel_->setVisible (false);
    bar_.refresh();          // the preference may have just changed
    repaint();
}

void OpenSynthEditor::paint (juce::Graphics& g)
{
    g.fillAll (osui::kBackground);

    if (draggingOver_)
    {
        g.setColour (osui::kAccentOsc.base.withAlpha (0.55f));
        g.drawRect (getLocalBounds(), 2);
    }
}

bool OpenSynthEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (f.endsWithIgnoreCase (".fxp")
            || f.endsWithIgnoreCase (".SerumPreset")
            || f.endsWithIgnoreCase (".vital"))
            return true;
    return false;
}

void OpenSynthEditor::fileDragEnter (const juce::StringArray&, int, int)
{
    draggingOver_ = true;
    repaint();
}

void OpenSynthEditor::fileDragExit (const juce::StringArray&)
{
    draggingOver_ = false;
    repaint();
}

void OpenSynthEditor::filesDropped (const juce::StringArray& files, int, int)
{
    draggingOver_ = false;
    repaint();

    for (const auto& f : files)
        if (proc_.importPreset (juce::File (f)))
            break;

    bar_.refresh();
}

void OpenSynthEditor::chooseAndImport()
{
    chooser_ = std::make_unique<juce::FileChooser> (
        "Load a Serum or Vital preset",
        proc_.lastPresetDir,
        "*.fxp;*.SerumPreset;*.vital");

    const auto flags = juce::FileBrowserComponent::openMode
                     | juce::FileBrowserComponent::canSelectFiles;

    chooser_->launchAsync (flags, [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (file == juce::File())
            return;

        proc_.importPreset (file);
        bar_.refresh();
        // the timer picks the new values up on its next tick
    });
}

void OpenSynthEditor::showStatus()
{
    bar_.refresh();
}
