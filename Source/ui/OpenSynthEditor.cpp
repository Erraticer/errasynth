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
        constexpr int kDockTileGap = 4;
        constexpr int kDockRailH = 26;
        constexpr int kDockRailGap = 3;
        constexpr int kDockDetailGap = 4;

        // "lfo_3" -> 3, "macro_control_2" -> 2, "random" -> 0. The engine names
        // its own sources, so this is how a source finds the module layout that
        // describes it: envLayout(3) is what env_3's knobs come from.
        int indexFromSource (const std::string& source)
        {
            const auto lastUnderscore = source.rfind ('_');
            if (lastUnderscore == std::string::npos || lastUnderscore + 1 >= source.size())
                return 0;
            return juce::String (source.substr (lastUnderscore + 1)).getIntValue();
        }

        // The families, the colours and the short names all live in ModDrag.h:
        // a tile, the band it draws across a control, the menu that edits the
        // connection and the matrix row that lists it should agree on what a
        // source is called, and four copies would not.
        const char* const kFamilyOrder[] = { "ENV", "LFO", "RND", "MACRO", "PERF" };
    }

    ModSourceDock::ModSourceDock (OpenSynthAudioProcessor& proc) : proc_ (proc)
    {
        addAndMakeVisible (detail_);
        buildFamilies();
        openFamilyFromEnvironment();
        refreshBadges();
        startTimerHz (4);              // slow poll: only the connection badges move
    }

    // Start on a named family, for anything that cannot click the rail.
    //
    // Opening the family beforehand is what keeps a test aimed at the curve from
    // first having to press a juce::Button, which a posted message is a poor way
    // to do: the button only fires if it believes the pointer is over it at the
    // moment of release, and the first press after a window appears can be
    // dropped outright - measured, not assumed. The same escape hatch as
    // OPEN_SYNTH_TAB, and for the same reason: a state you cannot reliably get
    // into by clicking is a state that should be reachable by asking.
    void ModSourceDock::openFamilyFromEnvironment()
    {
        const auto want = juce::SystemStats::getEnvironmentVariable ("OPEN_SYNTH_DOCK", "");
        if (want.isEmpty())
            return;

        for (int i = 0; i < (int) families_.size(); ++i)
            if (families_[(size_t) i].title == want)
            {
                showFamily (i);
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

        // Once, on the first tick after the window is on screen: the tiles are
        // laid out before they have a screen position, and this is the earliest
        // point at which their real rectangles are known. A test that has to
        // click one can then read them instead of re-deriving the layout - which
        // is how the first attempt at this managed to miss every time.
        // Re-dump when the curve moves, not only when the family changes. A
        // power handle sits on the rendered curve, so the rectangle published
        // for it goes stale the moment the shape changes - and a reader aiming
        // at the old one presses empty space, which reads as a broken control
        // rather than as a stale reading.
        if (dumpedLayout_ && moddrag::traceEnabled() && isShowing())
        {
            int renders = -1;
            if (auto* curve = dynamic_cast<LfoCurveEditor*> (detailView_.get()))
                renders = curve->engineRenderCount();
            if (renders != dumpedRenderCount_)
                dumpedLayout_ = false;
        }

        if (! dumpedLayout_ && moddrag::traceEnabled() && isShowing() && ! tiles_.isEmpty())
        {
            dumpedLayout_ = true;
            moddrag::trace ("dock        screen " + getScreenBounds().toString()
                            + "  families " + juce::String ((int) families_.size())
                            + "  showing " + juce::String (family_));

            // The frame every rectangle below is expressed in. A window can move
            // between the dump and whatever reads it - Windows re-places a
            // freshly shown window, and the standalone restores a remembered
            // position - so the dump says where its own origin was and a reader
            // converts with the difference instead of assuming it is still
            // there. Without this a test aims at where the dock used to be, and
            // the miss looks like a broken control rather than a stale reading.
            if (auto* top = getTopLevelComponent())
                moddrag::trace ("window      screen " + top->getScreenBounds().toString());

            for (int i = 0; i < rail_.size(); ++i)
                moddrag::trace ("rail " + rail_[i]->getButtonText() + "  screen "
                                + rail_[i]->getScreenBounds().toString()
                                + (i == family_ ? "  SELECTED" : ""));
            for (auto* tile : tiles_)
                moddrag::trace ("tile        " + tile->label() + "  screen "
                                + tile->getScreenBounds().toString()
                                + "  src " + juce::String (tile->source())
                                + (tile->source() == member_ ? "  SELECTED" : ""));
            for (int i = 0; i < detailPanels_.size(); ++i)
                moddrag::trace ("detail      group " + juce::String (i) + "  screen "
                                + detailPanels_[i]->getScreenBounds().toString());

            // The curve editor owns the handles inside the plot, so it publishes
            // them rather than leaving a test to derive the mapping from the plot
            // rectangle - the handles sit on the current shape, and the shape is
            // the engine's. Same reason the tiles are dumped at all.
            auto* curve = dynamic_cast<LfoCurveEditor*> (detailView_.get());
            if (curve != nullptr)
            {
                curve->dumpHandles();
                // Remember which render these rectangles describe, so the tick
                // above can tell when they stop describing anything. A family
                // with no curve publishes no handles, and -1 never differs.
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
        for (auto* tile : tiles_)
            tile->syncView();

        if (detailView_ != nullptr)
            detailView_->syncFromEngine();

        for (auto* panel : detailPanels_)
            panel->syncFromEngine();
    }

    void ModSourceDock::setDropHintVisible (bool on)
    {
        for (auto* panel : detailPanels_)
            panel->setDropHintVisible (on);
    }

    void ModSourceDock::setShowInMatrixHandler (std::function<void()> fn)
    {
        matrixHandler_ = fn;
        for (auto* panel : detailPanels_)
            panel->setShowInMatrixHandler (fn);
    }

    void ModSourceDock::buildFamilies()
    {
        auto names = proc_.modulationSources();
        if (names == builtFrom_)
            return;

        builtFrom_ = names;

        // The engine hands these back alphabetically, which would interleave the
        // LFOs with "lift" and put every performance control above the
        // envelopes. Group first, then emit in the order a player reaches for.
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

        families_.clear();
        for (const char* wanted : kFamilyOrder)
            for (const auto& family : found)
                if (family.title == juce::String (wanted))
                    families_.push_back (family);

        // Anything the engine grew that this file has never heard of still gets
        // a rail button rather than being dropped on the floor.
        for (const auto& family : found)
        {
            bool known = false;
            for (const char* wanted : kFamilyOrder)
                if (family.title == juce::String (wanted))
                    known = true;
            if (! known)
                families_.push_back (family);
        }

        rail_.clear();
        for (int i = 0; i < (int) families_.size(); ++i)
        {
            auto* button = new RailButton (families_[(size_t) i].title,
                                           families_[(size_t) i].colour);
            button->onClick = [this, i] { showFamily (i); };
            addAndMakeVisible (*button);
            rail_.add (button);
        }

        showFamily (0);
    }

    void ModSourceDock::showFamily (int index)
    {
        if (families_.empty())
            return;

        family_ = juce::jlimit (0, (int) families_.size() - 1, index);
        for (int i = 0; i < rail_.size(); ++i)
            rail_[i]->setToggleState (i == family_, juce::dontSendNotification);

        // The selected source is not carried across families: "ENV 3" and
        // "LFO 3" are different things and a dock that opened on the wrong one
        // would look like it had ignored the click.
        member_.clear();
        rebuildTiles();
        refreshBadges();

        // Re-dump for the new family. The dump exists so a test can aim at a
        // tile by reading where it is; one dump per family is what that needs,
        // and it only happens when tracing is on.
        dumpedLayout_ = false;

        resized();
        repaint();
    }

    void ModSourceDock::rebuildTiles()
    {
        tiles_.clear();

        if (families_.empty())
            return;

        const Family& family = families_[(size_t) family_];

        for (const auto& name : family.members)
        {
            std::unique_ptr<EngineView> view;
            const int index = indexFromSource (name);
            const juce::String kind (moddrag::familyOf (name));

            if (! osui::viewsDisabled())
            {
                if (kind == "ENV" && index > 0)
                    view = std::make_unique<EnvCurveView> (proc_, index);
                else if (kind == "LFO" && index > 0)
                    view = std::make_unique<LfoShapeView> (proc_, index);
                else if (kind == "RND" && index > 0)
                    view = std::make_unique<RandomShapeView> (proc_, index);
                else if (kind == "MACRO" && index > 0)
                    view = std::make_unique<MacroBarView> (proc_, index);
                else
                    view = std::make_unique<PerfGlyphView> (proc_, name, moddrag::sourceLabel (name));
            }

            auto* tile = new Tile (name, moddrag::sourceLabel (name), family.colour, std::move (view),
                                   [this] (const std::string& source)
                                   {
                                       if (onDragSource != nullptr)
                                           onDragSource (source);
                                   });

            tile->onPick_ = [this] (const std::string& source)
            {
                const Family& current = families_[(size_t) family_];
                for (int i = 0; i < (int) current.members.size(); ++i)
                    if (current.members[(size_t) i] == source)
                    {
                        selectMember (current, i);
                        return;
                    }
            };

            addAndMakeVisible (*tile);
            tiles_.add (tile);
        }

        if (member_.empty() && ! family.members.empty())
            member_ = family.members.front();

        for (auto* tile : tiles_)
            tile->setSelected (tile->source() == member_);

        rebuildDetail();
    }

    void ModSourceDock::selectMember (const Family& family, int index)
    {
        if (index < 0 || index >= (int) family.members.size())
            return;

        const std::string& source = family.members[(size_t) index];
        if (source == member_)
            return;

        member_ = source;
        for (auto* tile : tiles_)
            tile->setSelected (tile->source() == member_);

        rebuildDetail();
        resized();
        repaint();
    }

    std::unique_ptr<EngineView> ModSourceDock::makeEditor (OpenSynthAudioProcessor& proc,
                                                           const std::string& source)
    {
        if (osui::viewsDisabled())
            return nullptr;

        const int index = indexFromSource (source);
        const juce::String kind (moddrag::familyOf (source));

        // Only the LFO's shape is editable, and only the LFO's editor is worth
        // 268px. An envelope's shape is its six times and three powers, all of
        // which are already knobs to the right - vital draws no curve in its own
        // envelope panel for that reason - so the curve here is a readout of
        // what those knobs add up to. A random source has a style, not a curve;
        // its legend belongs in the tile where it is a comparison, not here
        // where it would be one picture of four possibilities.
        if (kind == "LFO" && index > 0)
            return std::make_unique<LfoCurveEditor> (proc, index);
        if (kind == "ENV" && index > 0)
            return std::make_unique<EnvCurveView> (proc, index);

        return nullptr;
    }

    void ModSourceDock::rebuildDetail()
    {
        if (member_ == detailFor_)
            return;

        detailFor_ = member_;
        detailPanels_.clear();
        detailCols_.clear();
        detailView_ = makeEditor (proc_, member_);
        if (detailView_ != nullptr)
        {
            detailView_->setCaptionVisible (true);
            detail_.addAndMakeVisible (*detailView_);
        }

        const Layout layout = dockLayoutFor (member_);
        const Accent accent = osui::accentForName (member_);

        for (const auto& group : layout)
        {
            if (group.params.empty())
                continue;

            // One group per panel, no title bar, and the panels sit side by
            // side. Stacking them the way a page does would need a row of
            // height for each, and the dock has one row to give.
            //
            // fitColumns: a page gives "LFO RATE" enough width for four
            // dropdowns; a third of the dock's width does not, and four 60px
            // dropdowns show the first letter of "Trigger". The band is 96px
            // tall, which is two rows of short cells, so the group wraps
            // instead - the panel is the only thing that knows both numbers.
            auto* panel = new ParamPanel (proc_, group.title, Layout { group }, accent,
                                          std::string(), 8, false, true);
            panel->setShowInMatrixHandler (matrixHandler_);
            detail_.addAndMakeVisible (*panel);
            detailPanels_.add (panel);

            const int count = (int) group.params.size();
            detailCols_.push_back (group.columns > 0 ? juce::jmin (count, group.columns) : count);
        }

        // A source with no parameters (a wheel, a note number) has nothing to
        // put here, and an empty band would cost 100px of a page for nothing.
        jassert (detailPanels_.isEmpty() || ! detailCols_.empty());
    }

    void ModSourceDock::layoutTiles (juce::Rectangle<int> area)
    {
        const int n = tiles_.size();
        if (n <= 0)
            return;

        // Capped and centred. Four macros sharing the full width are four 250px
        // cards holding a 40px bar, and a family with two members would be worse:
        // the same mistake as a dropdown given 500px to hold the word "Analog".
        // A cap keeps a card the size of its content, and centring keeps the row
        // from looking like it fell over to the left.
        constexpr int kMaxTileW = 208;
        const int gaps = kDockTileGap * (n - 1);
        const int share = juce::jmax (40, (area.getWidth() - gaps) / n);
        const int width = juce::jmin (share, kMaxTileW);
        int x = area.getX() + juce::jmax (0, (area.getWidth() - (width * n + gaps)) / 2);

        for (int i = 0; i < n; ++i)
        {
            tiles_[i]->setBounds (x, area.getY(), width, area.getHeight());
            x += width + kDockTileGap;
        }
    }

    void ModSourceDock::layoutDetail()
    {
        if (detailView_ != nullptr)
        {
            // The curve takes a fixed width rather than a share, so it does not
            // change size when the selected source changes from LFO 1 to LFO 4 -
            // a picture that resizes between one click and the next reads as a
            // different picture.
            const int w = juce::jmin (osui::metrics::kDockEditorW,
                                      juce::jmax (0, detail_.getWidth() - 240));
            detailView_->setBounds (0, 0, w, detail_.getHeight());
            detailViewOffset_ = w + kDockDetailGap;
        }
        else
        {
            detailViewOffset_ = 0;
        }

        const int n = detailPanels_.size();
        if (n <= 0)
            return;

        int totalCols = 0;
        for (int cols : detailCols_)
            totalCols += cols;
        if (totalCols <= 0)
            totalCols = 1;

        const int avail = juce::jmax (1, detail_.getWidth() - detailViewOffset_);
        const int gaps = kDockDetailGap * (n - 1);
        const int usable = juce::jmax (1, avail - gaps);

        // Per column, for the same reason the tiles are capped: a macro has one
        // group of one control, and stretched across the row it was a 900px box
        // holding a single knob. Nine columns of an envelope still get their
        // share, because nine columns is wider than the cap.
        constexpr int kMaxColW = 104;
        std::vector<int> widths ((size_t) n, 0);
        int total = 0;
        for (int i = 0; i < n; ++i)
        {
            widths[(size_t) i] = juce::jmin (
                juce::roundToInt ((double) usable * (double) detailCols_[(size_t) i] / (double) totalCols),
                detailCols_[(size_t) i] * kMaxColW);
            total += widths[(size_t) i];
        }

        int x = detailViewOffset_ + juce::jmax (0, (avail - total - gaps) / 2);
        for (int i = 0; i < n; ++i)
        {
            detailPanels_[i]->setBounds (x, 0, juce::jmax (30, widths[(size_t) i]), detail_.getHeight());
            x += widths[(size_t) i] + kDockDetailGap;
        }
    }

    void ModSourceDock::refreshBadges()
    {
        std::map<std::string, int> counts;
        for (const auto& link : proc_.modulationLinks())
            if (! link.bypassed)
                ++counts[link.source];

        for (auto* tile : tiles_)
        {
            const auto it = counts.find (tile->source());
            tile->setCount (it == counts.end() ? 0 : it->second);
        }
    }

    void ModSourceDock::resized()
    {
        auto r = getLocalBounds().reduced (osui::metrics::kDockPad);
        r.removeFromTop (osui::metrics::kDockHeaderH);

        auto rail = r.removeFromLeft (osui::metrics::kDockRailW);
        r.removeFromLeft (osui::metrics::kDockGap);

        const int railTotal = rail_.size() * (kDockRailH + kDockRailGap) - kDockRailGap;
        int y = rail.getY() + juce::jmax (0, (rail.getHeight() - railTotal) / 2);
        for (auto* button : rail_)
        {
            button->setBounds (rail.getX(), y, rail.getWidth(), kDockRailH);
            y += kDockRailH + kDockRailGap;
        }

        // No parameters to show means no detail band, and the tiles grow into
        // the space instead of leaving a hole above the keyboard.
        const bool hasDetail = ! detailPanels_.isEmpty();
        detail_.setVisible (hasDetail);

        auto tilesArea = hasDetail ? r.removeFromTop (osui::metrics::kDockTileH) : r;
        layoutTiles (tilesArea);

        if (hasDetail)
        {
            r.removeFromTop (osui::metrics::kDockGap);
            detail_.setBounds (r);
            layoutDetail();
        }
    }

    void ModSourceDock::paint (juce::Graphics& g)
    {
        g.fillAll (osui::kWidgetBg.darker (0.35f));

        // A hairline along the top, so the dock reads as a rail the pages sit
        // on rather than as the last band of the page above it.
        g.setColour (osui::kBody.withAlpha (0.4f));
        g.fillRect (0, 0, getWidth(), 1);

        auto header = getLocalBounds().reduced (osui::metrics::kDockPad, 0)
                                     .removeFromTop (osui::metrics::kDockHeaderH);
        g.setColour (osui::kBodyText.withAlpha (0.7f));
        g.setFont (osui::labelFont (9.0f));
        g.drawText ("MOD SOURCES", header, juce::Justification::centredLeft, false);

        g.setColour (osui::kBodyText.withAlpha (0.45f));
        g.drawText ("drag a tile onto any control   -   click a tile to edit it",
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
