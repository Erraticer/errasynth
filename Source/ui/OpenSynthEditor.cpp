#include "OpenSynthEditor.h"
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
    }

    void PresetBar::resized()
    {
        auto r = getLocalBounds().reduced (7, 5);
        import_.setBounds (r.removeFromLeft (86));
        r.removeFromLeft (12);
        port_.setBounds (r.removeFromRight (112));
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
        addAndMakeVisible (*panel);

        // Weight the panel by how much it actually holds, so a filter with
        // fifteen live controls does not get the same slice of the page as a
        // two-knob global box.
        int useful = 0;
        for (const auto& group : layout)
            for (const auto& name : group.params)
                if (name != onParam && hasEngineControl (proc_, name) && detailsFor (name) != nullptr)
                    ++useful;

        entries_.push_back ({ panel, juce::jmax (1, useful) });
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
        const int cw = (r.getWidth()  - (cols - 1) * gap) / cols;
        const int ch = (r.getHeight() - (rows - 1) * gap) / rows;

        for (int i = 0; i < n; ++i)
            entries_[(size_t) i].panel->setBounds (r.getX() + (i % cols) * (cw + gap),
                                                   r.getY() + (i / cols) * (ch + gap),
                                                   cw, ch);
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
      keyboard_ (*proc.engine().getKeyboardState(),
                 juce::MidiKeyboardComponent::horizontalKeyboard)
{
    jassert (proc.engine().getKeyboardState() != nullptr);
    setLookAndFeel (&laf_);

    addAndMakeVisible (bar_);
    bar_.onImport = [this] { chooseAndImport(); };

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
                panel.setHeaderView (std::make_unique<osui::WaveView> (proc_, i), 42);
        }
        // The noise layer names an external sample, so show which one loaded and
        // its shape - otherwise a missing reference is silent with no explanation.
        auto& samplePanel = addPanel (*page, "SAMPLE", osui::sampleLayout(),
                                      osui::kAccentOsc, "sample_on");
        if (! osui::viewsDisabled())
            samplePanel.setHeaderView (std::make_unique<osui::SampleView> (proc_), 42);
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
                panel.setHeaderView (std::make_unique<osui::EnvCurveView> (proc_, i), 54);
        }
        addPage ("ENV", page, 3);
    }

    // ---- LFO ---------------------------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        for (int i = 1; i <= 8; ++i)
        {
            auto& panel = addPanel (*page, "LFO " + juce::String (i), osui::lfoLayout (i),
                                    osui::kAccentLfo);
            // The shape is engine state, not a parameter, so the picture is the
            // only place it is visible at all.
            if (! osui::viewsDisabled())
                panel.setHeaderView (std::make_unique<osui::LfoShapeView> (proc_, i), 46);
        }
        addPage ("LFO", page, 4);
    }

    // ---- RANDOM ------------------------------------------------------------
    //  Its own tab rather than sharing LFO's. Eight LFOs already fill two rows
    //  of four on a 762px window; adding the four random sources made it three
    //  rows, and the rows got so short that the knobs were not drawn at all -
    //  the panels degenerated into captions and readouts.
    {
        auto* page = new osui::ParamPage (proc_);
        for (int i = 1; i <= 4; ++i)
            addPanel (*page, "RANDOM " + juce::String (i), osui::randomLayout (i),
                      osui::kAccentRandom);
        addPage ("RANDOM", page, 2);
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
    {
        auto* page = new osui::ParamPage (proc_);
        struct Fx { const char* title; const char* prefix; osui::Layout layout; osui::Accent accent; };
        const Fx effects[] = {
            { "DISTORTION", "distortion_", osui::distortionLayout(), osui::kAccentDistort },
            { "CHORUS",     "chorus_",     osui::chorusLayout(),     osui::kAccentFx      },
            { "FLANGER",    "flanger_",    osui::flangerLayout(),    osui::kAccentFx      },
            { "PHASER",     "phaser_",     osui::phaserLayout(),     osui::kAccentFx      },
            { "COMPRESSOR", "compressor_", osui::compressorLayout(), osui::kAccentComp    },
            { "EQUALIZER",  "eq_",         osui::equalizerLayout(),  osui::kAccentEq      },
            { "DELAY",      "delay_",      osui::delayLayout(),      osui::kAccentDelay   },
            { "REVERB",     "reverb_",     osui::reverbLayout(),     osui::kAccentReverb  },
        };
        for (const auto& fx : effects)
            addPanel (*page, fx.title, fx.layout, fx.accent, std::string (fx.prefix) + "on");
        addPage ("FX", page, 4);
    }

    // ---- VOICE + everything else -------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        addPanel (*page, "VOICE",      osui::voiceLayout(),      osui::kAccentVoice);
        addPanel (*page, "PORTAMENTO", osui::portamentoLayout(), osui::kAccentVoice);
        addPanel (*page, "MACROS",     osui::macroLayout(),      osui::kAccentVoice);
        addPanel (*page, "WHEELS",     osui::wheelsLayout(),     osui::kAccentVoice);
        addPanel (*page, "GLOBAL",     osui::globalLayout(),     osui::kAccentVoice);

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

        addPage ("VOICE", page, 3);
    }
}

void OpenSynthEditor::timerCallback()
{
    for (auto* p : pages_)
        p->syncFromEngine();

    if (matrixPage_ != nullptr)
        matrixPage_->syncFromEngine();

    bar_.refresh();
}

void OpenSynthEditor::resized()
{
    auto r = getLocalBounds();
    bar_.setBounds (r.removeFromTop (osui::metrics::kBarHeight));
    keyboard_.setBounds (r.removeFromBottom (osui::metrics::kKeyboardHeight));
    tabs_.setBounds (r);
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
