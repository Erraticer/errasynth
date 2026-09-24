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
                                     const std::vector<std::string>& names,
                                     Accent accent,
                                     int columns,
                                     const std::string& onParam)
    {
        auto* panel = new ParamPanel (proc_, title, names, accent, columns, onParam);
        panels_.add (panel);
        addAndMakeVisible (*panel);

        int useful = 0;
        for (const auto& n : names)
            if (n != onParam && hasEngineControl (proc_, n) && detailsFor (n) != nullptr)
                ++useful;

        const int cols = juce::jmax (1, columns);
        entries_.push_back ({ panel, juce::jmax (1, (useful + cols - 1) / cols) });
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

    // Runs the caller's name list through the panel and remembers it, so the
    // catch-all tab at the end can find whatever nothing else took.
    auto addPanel = [&claimed] (osui::ParamPage& page, const juce::String& title,
                                const std::vector<std::string>& names,
                                osui::Accent accent, int columns,
                                const std::string& onParam = std::string())
    {
        page.addPanel (title, names, accent, columns, onParam);
        for (const auto& n : names)
            claimed.insert (n);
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
            addPanel (*page, "OSC " + juce::String (i),
                      osui::namesWithPrefix (proc_, "osc_" + n + "_"),
                      osui::kAccentOsc, 7, "osc_" + n + "_on");
        }
        addPanel (*page, "SAMPLE", osui::namesWithPrefix (proc_, "sample_"),
                  osui::kAccentOsc, 6, "sample_on");
        addPage ("OSC", page, 2);
    }

    // ---- FILTER ------------------------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        for (int i = 1; i <= 2; ++i)
        {
            const auto n = std::to_string (i);
            addPanel (*page, "FILTER " + juce::String (i),
                      osui::namesWithPrefix (proc_, "filter_" + n + "_"),
                      osui::kAccentFilter, 8, "filter_" + n + "_on");
        }
        addPanel (*page, "FILTER FX", osui::namesWithPrefix (proc_, "filter_fx_"),
                  osui::kAccentFilter, 8, "filter_fx_on");
        addPage ("FILTER", page, 3);
    }

    // ---- ENVELOPES ---------------------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        for (int i = 1; i <= 6; ++i)
        {
            const auto n = std::to_string (i);
            addPanel (*page, "ENV " + juce::String (i),
                      osui::namesWithPrefix (proc_, "env_" + n + "_"),
                      osui::kAccentEnv, 5);
        }
        addPage ("ENV", page, 3);
    }

    // ---- LFO + RANDOM ------------------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        for (int i = 1; i <= 8; ++i)
        {
            const auto n = std::to_string (i);
            addPanel (*page, "LFO " + juce::String (i),
                      osui::namesWithPrefix (proc_, "lfo_" + n + "_"),
                      osui::kAccentLfo, 6);
        }
        for (int i = 1; i <= 4; ++i)
        {
            const auto n = std::to_string (i);
            addPanel (*page, "RANDOM " + juce::String (i),
                      osui::namesWithPrefix (proc_, "random_" + n + "_"),
                      osui::kAccentRandom, 6);
        }
        addPage ("LFO", page, 4);
    }

    // ---- MODULATION MATRIX -------------------------------------------------
    {
        matrixPage_ = new osui::MatrixPage (proc_);
        tabs_.addTab ("MATRIX", osui::kPageBg, matrixPage_, true);
        for (auto& kv : proc_.engine().getControls())
            if (kv.first.compare (0, 11, "modulation_") == 0)
                claimed.insert (kv.first);
    }

    // ---- FX ----------------------------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        struct Fx { const char* prefix; const char* title; osui::Accent accent; int cols; };
        const Fx fx[] = {
            { "distortion_", "DISTORTION", osui::kAccentDistort, 6 },
            { "chorus_",     "CHORUS",     osui::kAccentFx,      6 },
            { "flanger_",    "FLANGER",    osui::kAccentFx,      6 },
            { "phaser_",     "PHASER",     osui::kAccentFx,      6 },
            { "compressor_", "COMPRESSOR", osui::kAccentComp,    6 },
            { "eq_",         "EQUALIZER",  osui::kAccentEq,      6 },
            { "delay_",      "DELAY",      osui::kAccentDelay,   6 },
            { "reverb_",     "REVERB",     osui::kAccentReverb,  6 },
        };
        for (const auto& f : fx)
        {
            auto names = osui::namesWithPrefix (proc_, f.prefix);
            if (names.empty())
                continue;
            addPanel (*page, f.title, names, f.accent, f.cols,
                      std::string (f.prefix) + "on");
        }
        addPage ("FX", page, 4);
    }

    // ---- VOICE + everything else -------------------------------------------
    {
        auto* page = new osui::ParamPage (proc_);
        addPanel (*page, "VOICE", osui::namesWithPrefix (proc_, "voice_"),
                  osui::kAccentVoice, 6);
        addPanel (*page, "PORTAMENTO", osui::namesWithPrefix (proc_, "portamento_"),
                  osui::kAccentVoice, 6);
        addPanel (*page, "MACROS", osui::namesWithPrefix (proc_, "macro_"),
                  osui::kAccentVoice, 6);
        addPanel (*page, "STEREO", osui::namesWithPrefix (proc_, "stereo_"),
                  osui::kAccentVoice, 6);

        // Everything the tabs above did not place. This is what guarantees the
        // editor cannot silently lose a parameter when the engine gains one.
        std::vector<std::string> leftover;
        for (const auto& kv : proc_.engine().getControls())
            if (claimed.count (kv.first) == 0)
                leftover.push_back (kv.first);
        if (! leftover.empty())
            addPanel (*page, "GLOBAL / OTHER", leftover, osui::kAccentVoice, 8);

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
