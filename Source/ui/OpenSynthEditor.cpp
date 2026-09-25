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
    //  FxRackStrip
    // ========================================================================
    //  Height of a cell's title row. The name and the on/off LED share it.
    static constexpr int kTitleRow = 16;

    FxRackStrip::FxRackStrip (OpenSynthAudioProcessor& proc) : proc_ (proc)
    {
        // Every name here is checked against the engine's own control list, so a
        // rename shows up as a missing cell instead of a dead switch.
        struct Spec { const char* title; const char* on; const char* mix; Accent accent; };
        const Spec specs[] = {
            { "DIST",   "distortion_on", "distortion_mix",  kAccentDistort },
            { "CHORUS", "chorus_on",     "chorus_dry_wet",  kAccentFx      },
            { "FLANGE", "flanger_on",    "flanger_dry_wet", kAccentFx      },
            { "PHASER", "phaser_on",     "phaser_dry_wet",  kAccentFx      },
            { "COMP",   "compressor_on", "compressor_mix",  kAccentComp    },
            { "EQ",     "eq_on",         nullptr,           kAccentEq      },
            { "DELAY",  "delay_on",      "delay_dry_wet",   kAccentDelay   },
            { "REVERB", "reverb_on",     "reverb_dry_wet",  kAccentReverb  },
            { "FILTER", "filter_fx_on",  "filter_fx_mix",   kAccentFilter  },
            // The tenth slot.  Appended rather than inserted so no existing cell
            // moves.  Ten cells in the strip's ~980px leaves each one ~94px, which
            // still fits a title, a 14px LED and a 44px mix bar - but it is the
            // tightest this row can go, so an eleventh effect needs a rethink of
            // the strip rather than another spec line.
            { "SHIFT",  "frequency_shifter_on", "frequency_shifter_dry_wet", kAccentFx },
        };

        for (const auto& spec : specs)
        {
            if (detailsFor (std::string (spec.on)) == nullptr)
                continue;                       // the engine does not have this effect

            Cell cell;
            cell.title = spec.title;

            auto* sw = new ControlSwitch (proc_, std::string (spec.on), spec.accent.base);
            controls_.add (sw);
            addAndMakeVisible (*sw);
            cell.on = sw;

            if (spec.mix != nullptr && detailsFor (std::string (spec.mix)) != nullptr)
            {
                // A knob reused as a horizontal bar: the strip gives the bar a
                // 20px row, which is enough to see and drag a mix but not to
                // draw a dial in. The track colours have to be set explicitly -
                // ControlKnob only sets the rotary ids, and JUCE's linear track
                // then falls back to a skin default that vanishes against this
                // background.
                auto* knob = new ControlKnob (proc_, std::string (spec.mix),
                                              spec.accent.base, spec.accent.tip);
                knob->setSliderStyle (juce::Slider::LinearHorizontal);
                // 50px is the width of the widest readout these parameters
                // produce ("100.0%"); narrower and the value arrives clipped to
                // "100.", which is worse than not showing it at all.
                knob->setTextBoxStyle (juce::Slider::TextBoxRight, false, 50,
                                       osui::metrics::kKnobValue);
                knob->setColour (juce::Slider::backgroundColourId,
                                 osui::kHeadingBg.brighter (0.18f));
                knob->setColour (juce::Slider::trackColourId,
                                 spec.accent.base.withAlpha (0.9f));
                knob->setColour (juce::Slider::thumbColourId, spec.accent.tip);
                knob->syncFromEngine();
                knob->updateText();       // setTextBoxStyle() rebuilt the readout
                controls_.add (knob);
                addAndMakeVisible (*knob);
                cell.mix = knob;
            }

            cells_.push_back (cell);
        }

        open_.setColour (juce::TextButton::buttonColourId, osui::kHeadingBg);
        open_.setColour (juce::TextButton::textColourOffId, osui::kHeadingText);
        open_.onClick = [this] { if (onOpenFx != nullptr) onOpenFx(); };
        addAndMakeVisible (open_);

        refresh();
    }

    void FxRackStrip::refresh()
    {
        for (auto& cell : cells_)
        {
            if (cell.on != nullptr)  cell.on->syncFromEngine();
            if (cell.mix != nullptr) cell.mix->syncFromEngine();
        }
    }

    void FxRackStrip::resized()
    {
        auto r = getLocalBounds().reduced (7, 5);
        open_.setBounds (r.removeFromRight (58).reduced (0, 5));
        r.removeFromRight (8);

        const int n = (int) cells_.size();
        if (n == 0)
            return;

        const int gap = 4;
        const int cw = (r.getWidth() - (n - 1) * gap) / n;
        for (auto& cell : cells_)
        {
            cell.area = r.removeFromLeft (cw);
            r.removeFromLeft (gap);

            auto inner = cell.area;
            // The LED rides the title row, so the full cell width below it
            // belongs to the dry/wet bar and its readout.
            auto titleRow = inner.removeFromTop (kTitleRow);
            if (cell.on != nullptr)
                cell.on->setBounds (titleRow.removeFromRight (16)
                                            .withSizeKeepingCentre (14, 14));
            inner.removeFromTop (3);
            if (cell.mix != nullptr)
                cell.mix->setBounds (inner.removeFromTop (20));
        }
    }

    void FxRackStrip::paint (juce::Graphics& g)
    {
        g.fillAll (osui::kWidgetBg);
        g.setColour (osui::kBody.withAlpha (0.5f));
        g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());

        g.setFont (osui::labelFont (10.5f));
        for (const auto& cell : cells_)
        {
            if (cell.area.isEmpty())
                continue;

            const bool on = cell.on != nullptr && cell.on->getToggleState();
            g.setColour (on ? osui::kHeadingText : osui::kOffText);
            // A module that is off keeps its name dim rather than disappearing:
            // the strip is also how you find an effect you have not switched on.
            g.drawText (cell.title, cell.area.withHeight (kTitleRow),
                        juce::Justification::centredLeft, false);
        }
    }

    // ========================================================================
    //  ParamPage
    // ========================================================================
    ParamPanel& ParamPage::addPanel (const juce::String& title,
                                     const Layout& layout,
                                     Accent accent,
                                     const std::string& onParam,
                                     int weight)
    {
        auto* panel = new ParamPanel (proc_, title, layout, accent, onParam);
        panels_.add (panel);
        addAndMakeVisible (*panel);

        // Weight the panel by how much it actually holds, so a filter with
        // fifteen live controls does not get the same slice of the page as a
        // two-knob global box. The caller can override that for the panels a
        // page wants to keep small.
        int useful = 0;
        for (const auto& group : layout)
            for (const auto& name : group.params)
                if (name != onParam && hasEngineControl (proc_, name) && detailsFor (name) != nullptr)
                    ++useful;

        entries_.push_back ({ panel, weight > 0 ? weight : juce::jmax (1, useful) });
        return *panel;
    }

    void ParamPage::syncFromEngine()
    {
        for (auto* p : panels_)
            p->syncFromEngine();
    }

    void ParamPage::resized()
    {
        const int n = (int) entries_.size();
        if (n == 0)
            return;

        auto r = getLocalBounds().reduced (osui::metrics::kPanelGap);
        if (r.getWidth() <= 0 || r.getHeight() <= 0)
            return;

        const int gap = osui::metrics::kPanelGap;
        const int cols = juce::jmin (gridCols_, n);
        const int rows = (n + cols - 1) / cols;
        const int cw = (r.getWidth() - (cols - 1) * gap) / cols;

        // A row takes height in proportion to the heaviest panel on it, so a page
        // can mix full modules with slim strips - the LFOs you reach for first and
        // the rest underneath - and still fill the window exactly. Without this a
        // page of twelve panels split evenly and the knobs stopped being drawn.
        std::vector<int> rowWeight ((size_t) rows, 1);
        for (int i = 0; i < n; ++i)
        {
            const size_t row = (size_t) (i / cols);
            rowWeight[row] = juce::jmax (rowWeight[row], entries_[(size_t) i].weight);
        }

        int totalWeight = 0;
        for (int w : rowWeight)
            totalWeight += w;

        const int freeH = r.getHeight() - (rows - 1) * gap;
        int y = r.getY();
        for (int row = 0; row < rows; ++row)
        {
            // the last row absorbs the rounding left over from the others
            const int h = (row == rows - 1)
                        ? r.getBottom() - y
                        : juce::roundToInt ((double) freeH * rowWeight[(size_t) row] / totalWeight);

            for (int col = 0; col < cols; ++col)
            {
                const int i = row * cols + col;
                if (i >= n)
                    break;
                entries_[(size_t) i].panel->setBounds (r.getX() + col * (cw + gap), y, cw, h);
            }
            y += h + gap;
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
}

// ============================================================================
//  OpenSynthEditor
// ============================================================================
OpenSynthEditor::OpenSynthEditor (OpenSynthAudioProcessor& proc)
    : juce::AudioProcessorEditor (&proc),
      proc_ (proc),
      bar_ (proc),
      rack_ (proc),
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

    // The rack lets you switch an effect on, or ride its dry/wet, without
    // leaving the tab you are on; its button jumps to the full FX page.
    addAndMakeVisible (rack_);
    rack_.onOpenFx = [this]
    {
        const auto names = tabs_.getTabbedButtonBar().getTabNames();
        for (int i = 0; i < names.size(); ++i)
            if (names[i].equalsIgnoreCase ("FX"))
                tabs_.setCurrentTabIndex (i);
    };

    tabs_.setTabBarDepth (osui::metrics::kTabHeight);
    tabs_.setOutline (0);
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
                                const std::string& onParam = std::string(),
                                int weight = 0) -> osui::ParamPanel&
    {
        auto& panel = page.addPanel (title, layout, accent, onParam, weight);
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

    // ---- OSC ---------------------------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        for (int i = 1; i <= 3; ++i)
        {
            const auto n = std::to_string (i);
            auto& panel = addPanel (*page, "OSC " + juce::String (i), osui::oscLayout (i),
                                    osui::kAccentOsc, "osc_" + n + "_on");
            // Serum and Vital both let you scrub the frame on the waveform, so
            // the picture doubles as the wave-frame control. It is deliberately
            // short: an OSC panel holds 29 parameters in ~200px of height, and
            // every pixel the picture takes comes off the knobs.
            if (! osui::viewsDisabled())
                panel.setHeaderView (std::make_unique<osui::WaveView> (proc_, i),
                                     osui::metrics::kWaveView);
        }
        // The noise layer names an external sample, so show which one loaded and
        // its shape - otherwise a missing reference is silent with no explanation.
        auto& samplePanel = addPanel (*page, "SAMPLE", osui::sampleLayout(),
                                      osui::kAccentOsc, "sample_on");
        if (! osui::viewsDisabled())
            samplePanel.setHeaderView (std::make_unique<osui::SampleView> (proc_),
                                       osui::metrics::kSampleView);
        addPage ("OSC", page, 2);
    }

    // ---- FILTER ------------------------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        for (int i = 1; i <= 2; ++i)
        {
            const auto n = std::to_string (i);
            addPanel (*page, "FILTER " + juce::String (i),
                      osui::filterLayout ("filter_" + n + "_"),
                      osui::kAccentFilter, "filter_" + n + "_on");
        }
        addPanel (*page, "FILTER FX", osui::filterLayout ("filter_fx_"),
                  osui::kAccentFilter, "filter_fx_on");
        addPage ("FILTER", page, 3);
    }

    // ---- ENVELOPES ---------------------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        for (int i = 1; i <= 6; ++i)
        {
            auto& panel = addPanel (*page, "ENV " + juce::String (i), osui::envLayout (i),
                                    osui::kAccentEnv);
            if (! osui::viewsDisabled())
                panel.setHeaderView (std::make_unique<osui::EnvCurveView> (proc_, i),
                                     osui::metrics::kShapeView);
        }
        addPage ("ENV", page, 3);
    }

    // ---- MODULATION SOURCES (LFOs + random) --------------------------------
    //  One tab, not two. Twelve panels fit because the page sizes rows by weight:
    //  LFO 1-4 keep full height and their shape views, 5-8 sit below with a little
    //  less, and the random sources - which hold the fewest controls - take the
    //  smallest slice. Splitting them evenly is what made the knobs disappear
    //  when this was first tried, and why random used to have its own tab.
    {
        auto* page = new osui::ParamPage (proc_);
        for (int i = 1; i <= 4; ++i)
        {
            auto& panel = addPanel (*page, "LFO " + juce::String (i), osui::lfoLayout (i),
                                    osui::kAccentLfo, std::string(), 16);
            // The shape is engine state, not a parameter, so the picture is the
            // only place it is visible at all.
            if (! osui::viewsDisabled())
                panel.setHeaderView (std::make_unique<osui::LfoShapeView> (proc_, i),
                                     osui::metrics::kShapeView);
        }
        for (int i = 5; i <= 8; ++i)
            addPanel (*page, "LFO " + juce::String (i), osui::lfoLayout (i),
                      osui::kAccentLfo, std::string(), 13);
        for (int i = 1; i <= 4; ++i)
            addPanel (*page, "RANDOM " + juce::String (i), osui::randomLayout (i),
                      osui::kAccentRandom, std::string(), 10);
        addPage ("MOD", page, 4);
    }

    // ---- MODULATION MATRIX -------------------------------------------------
    {
        matrixPage_ = new osui::MatrixPage (proc_);
        tabs_.addTab ("MATRIX", osui::kPageBg, matrixPage_, true);
        for (const auto& kv : proc_.engine().getControls())
            if (kv.first.compare (0, 11, "modulation_") == 0)
                claimed.insert (kv.first);
    }

    // ---- FX ----------------------------------------------------------------
    //  Nine panels, five wide: at four columns the ninth panel opens a third row
    //  and every panel on the page loses its knobs to make room for it, because
    //  the page is a fixed height. The trade is that each panel is narrower, so
    //  the groups that want five cells across have less width per cell than they
    //  used to.
    //
    //  A row is as tall as the heaviest panel on it, and the default weight is
    //  the panel's control count, which is a poor proxy for height - the
    //  compressor carries nineteen controls because all three of its bands have
    //  five of them, but they fit in five grid rows, and left alone it would
    //  take the second row away from the reverb, whose eight grid rows are what
    //  actually need the space. So the two panels whose control count overstates
    //  them are weighted down and the reverb is weighted up. The split that
    //  results, 16:19, keeps every knob on the page at least as large as it was
    //  when the page held eight panels.
    {
        auto* page = new osui::ParamPage (proc_);
        struct Fx { const char* title; const char* prefix; osui::Layout layout;
                    osui::Accent accent; int weight; };
        const Fx effects[] = {
            { "DISTORTION", "distortion_", osui::distortionLayout(), osui::kAccentDistort, 0 },
            { "CHORUS",     "chorus_",     osui::chorusLayout(),     osui::kAccentFx,      16 },
            { "FLANGER",    "flanger_",    osui::flangerLayout(),    osui::kAccentFx,      0 },
            { "PHASER",     "phaser_",     osui::phaserLayout(),     osui::kAccentFx,      0 },
            { "COMPRESSOR", "compressor_", osui::compressorLayout(), osui::kAccentComp,    16 },
            { "EQUALIZER",  "eq_",         osui::equalizerLayout(),  osui::kAccentEq,      0 },
            { "DELAY",      "delay_",      osui::delayLayout(),      osui::kAccentDelay,   0 },
            { "REVERB",     "reverb_",     osui::reverbLayout(),     osui::kAccentReverb,  19 },
            { "SHIFT",      "frequency_shifter_", osui::frequencyShifterLayout(),
              osui::kAccentFx, 0 },
        };
        for (const auto& fx : effects)
            addPanel (*page, fx.title, fx.layout, fx.accent,
                      std::string (fx.prefix) + "on", fx.weight);
        addPage ("FX", page, 5);
    }

    // ---- VOICE + everything else -------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        addPanel (*page, "VOICE",      osui::voiceLayout(),      osui::kAccentVoice);
        addPanel (*page, "PORTAMENTO", osui::portamentoLayout(), osui::kAccentVoice);
        addPanel (*page, "MACROS",     osui::macroLayout(),      osui::kAccentVoice);
        addPanel (*page, "WHEELS",     osui::wheelsLayout(),     osui::kAccentVoice);
        addPanel (*page, "GLOBAL",     osui::globalLayout(),     osui::kAccentVoice);
        // the wavetable view switches, moved off the oscillator panels
        addPanel (*page, "DISPLAY",    osui::displayLayout(),    osui::kAccentVoice);

        // Anything the layouts above did not name. This is what guarantees the
        // editor cannot silently lose a parameter when the engine gains one.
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

        addPage ("VOICE", page, 4);
    }
}

void OpenSynthEditor::timerCallback()
{
    for (auto* p : pages_)
        p->syncFromEngine();

    if (matrixPage_ != nullptr)
        matrixPage_->syncFromEngine();

    rack_.refresh();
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
    rack_.setBounds (r.removeFromTop (osui::metrics::kRackHeight));
    keyboard_.setBounds (r.removeFromBottom (osui::metrics::kKeyboardHeight));
    tabs_.setBounds (r);

    // Full window, including the bar and the keyboard: the report is about this
    // preset, and leaving half the editor live underneath it invites edits to a
    // patch the user is being told is incomplete.
    if (reportPanel_ != nullptr)
        reportPanel_->setBounds (getLocalBounds());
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
