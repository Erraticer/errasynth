#include "PluginEditor.h"
#include "ErraTrace.h"               // which teardown step froze the host
#include "default_look_and_feel.h"
#include "load_save.h"
#include "ui/ErraSynthTheme.h"       // the shared palette: the strip is furniture, not a module

#include <cstdlib>


// ================= toolbar =================
namespace
{
    // The strip is furniture, not a module, so it takes the palette instead of
    // owning colours. These four names are roles *inside the bar* - which of the
    // palette's colours plays "background", "text", "accent" and "bad" in this
    // one component - and the values behind them are the skin's. They used to be
    // Vital's skin values copied in as literals, which says the same thing with
    // no way to reskin it.
    //
    // The "bad" red is the palette's filter tip (0xffff8180). The palette has no
    // error red of its own yet, and this toolbar only exists in the official-UI
    // build, so borrowing the red that is already there beats inventing a key
    // used by one label. Give it its own key when a second caller wants one.
    const juce::Colour kBarBg     { oslaf::kTextBg };
    const juce::Colour kBarText   { oslaf::kHeadingText };
    const juce::Colour kBarAccent { oslaf::kOsc };
    const juce::Colour kBarBad    { oslaf::kFilter2 };
}

ErraSynthToolbar::ErraSynthToolbar (ErraSynthAudioProcessor& p) : proc_ (p)
{
    importButton_.setColour (juce::TextButton::buttonColourId, kBarBg.brighter (0.18f));
    importButton_.setColour (juce::TextButton::textColourOffId, kBarAccent);
    importButton_.onClick = [this] { choosePreset(); };
    addAndMakeVisible (importButton_);

    //  15px folds onto the display layer (16) - the strip's one title. valueFont
    //  rather than labelFont because it was set bold and the preset name is the
    //  strip's readout, not a caption beside a control.
    presetLabel_.setFont (osui::valueFont (15.0f));
    presetLabel_.setColour (juce::Label::textColourId, kBarText);
    presetLabel_.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (presetLabel_);

    statusLabel_.setFont (osui::labelFont (13.0f));
    statusLabel_.setColour (juce::Label::textColourId, kBarText.withAlpha (0.7f));
    statusLabel_.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (statusLabel_);

    lastDir_ = proc_.lastPresetDir;
    refresh();
}

ErraSynthToolbar::~ErraSynthToolbar() = default;

void ErraSynthToolbar::refresh()
{
    // Show the external-control port so it is discoverable without reading files.
    juce::String title = "ErraSynth   " + proc_.engine().getPresetName();
    if (const int port = proc_.getControlPort(); port > 0)
        title << "      control :" << port;

    presetLabel_.setText (title, juce::dontSendNotification);
    statusLabel_.setText (proc_.lastImportMessage, juce::dontSendNotification);
    statusLabel_.setColour (juce::Label::textColourId,
                            proc_.lastImportOk ? kBarText.withAlpha (0.7f) : kBarBad);
}

void ErraSynthToolbar::paint (juce::Graphics& g)
{
    g.fillAll (kBarBg);
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
}

void ErraSynthToolbar::resized()
{
    auto area = getLocalBounds().reduced (6, 4);
    importButton_.setBounds (area.removeFromLeft (96));
    area.removeFromLeft (10);
    statusLabel_.setBounds (area.removeFromRight (juce::jmax (120, area.getWidth() / 3)));
    presetLabel_.setBounds (area);
}

void ErraSynthToolbar::choosePreset()
{
    juce::String filters = "*.errasynth;*.fxp;*.SerumPreset;*.vital";
    chooser_ = std::make_unique<juce::FileChooser> ("Import a preset",
                                                    lastDir_.isDirectory() ? lastDir_
                                                                           : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                    filters);
    chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                           [this] (const juce::FileChooser& fc)
                           {
                               auto result = fc.getResult();
                               if (result.existsAsFile())
                                   import (result);
                           });
}

void ErraSynthToolbar::import (const juce::File& f)
{
    // a preset load rebuilds the engine state wholesale, so the audio thread must
    // not be inside the engine while it happens (importPreset does that itself)
    proc_.importPreset (f);
    lastDir_ = f.getParentDirectory();
    proc_.lastPresetDir = lastDir_;
    refresh();
}

bool ErraSynthToolbar::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (f.endsWithIgnoreCase (".fxp") || f.endsWithIgnoreCase (".SerumPreset")
            || f.endsWithIgnoreCase (".vital") || f.endsWithIgnoreCase (".errasynth"))
            return true;
    return false;
}

void ErraSynthToolbar::filesDropped (const juce::StringArray& files, int, int)
{
    if (! files.isEmpty())
        import (juce::File (files[0]));
}

// ================= editor =================
ErraSynthAudioProcessorEditor::ErraSynthAudioProcessorEditor (ErraSynthAudioProcessor& p)
    : juce::AudioProcessorEditor (&p),
      SynthGuiInterface (&p.engine()),
      proc_ (p),
      toolbar_ (p)
{

    // Vital's own look and feel. Note this is set on the editor only - setting the
    // *global* default would repaint the host's window too.
    setLookAndFeel (DefaultLookAndFeel::instance());

    gui_->reset();
    gui_->setOscilloscopeMemory (proc_.engine().getOscilloscopeMemory());
    gui_->setAudioMemory (proc_.engine().getAudioMemory());
    gui_->animate (LoadSave::shouldAnimateWidgets());

    addAndMakeVisible (toolbar_);
    addAndMakeVisible (gui_.get());

    setResizable (true, true);

    // OpenSynth fork patch ----------------------------------------------------
    // Vital's own size, not a scaled-down copy of it. The window is made
    // kDefaultWindowWidth logical pixels wide so that vital's
    // ratio = width / 1400 * monitor_scale comes out at exactly the monitor
    // scale - which is what it computes on its own machine, and the only value
    // that leaves its widgets at their designed size. Height is whatever the
    // work area has (see getDesignHeight); the layout absorbs the difference in
    // the keyboard strip rather than shrinking everything to fit.

    const int designWidth  = getDesignWidth();
    const int designHeight = getDesignHeight();
    setSize (designWidth, designHeight);

    // Window resizing stays available - vital is fluid and lays out at any
    // size - but the size is pinned on start-up, because a standalone run
    // otherwise restores whatever it saved last time (1737x1406 was seen),
    // which is a different aspect and leaves the pages inset and scaled.
    //
    // The limits alone do NOT do it here: MainContentComponent runs
    // handleMovedOrResized() at juce_StandaloneFilterWindow.h:950, while
    // creating the window, and that happens before this constructor body - so
    // the window is already sized before a constrainer exists. resized()
    // therefore re-asserts the design size once the peer is up.
    setResizeLimits (designWidth, designHeight, designWidth * 2, designHeight * 2);
    // -------------------------------------------------------------------------

    // A test hook, for the same reason ErraSynthEditor has one: a page is opened
    // by clicking its tab, and a click cannot be posted to a JUCE component, so
    // without this the EFFECTS, MATRIX and ADVANCED pages of the interface are
    // unreachable from an automated run. It matters here more than there: EFFECTS
    // is the page the kNumEffects crash lived on, and "it starts" is not evidence
    // that that page lays out. ERRA_SYNTH_TAB=EFFECTS opens straight to it.
    //
    // Goes through FullInterface::selectTab rather than tabSelected: the latter
    // switches the page but never moves the tab strip, so an automated run could
    // not tell which page it had actually opened.
    if (const char* wanted = std::getenv ("ERRA_SYNTH_TAB"))
    {
        //  Current tab strip: AI | OSC | SAMPLE | FX | MODULES | MATRIX | ROLL |
        //  REC | TRANSCRIBE | PRESETS. The old names (VOICE/SAMPLE/EFFECTS/
        //  MATRIX/ADVANCED) were five tabs and matched by index, so every name
        //  in this list pointed at the wrong page after the strip grew - and
        //  "OSC", the one name a test actually asks for, was not in the list at
        //  all, which made ERRA_SYNTH_TAB=OSC silently do nothing. The same
        //  thing then happened again when MATCH became TRANSCRIBE: PRESETS was
        //  left pointing at index 8, which is TRANSCRIBE, so asking for PRESETS
        //  opened the wrong page and TRANSCRIBE could not be reached at all.
        static const char* const kTabNames[] = {
            "AI", "OSC", "SAMPLE", "FX", "MODULES", "MATRIX", "ROLL", "REC",
            "TRANSCRIBE", "PRESETS",
            //  Old spellings, kept so existing scripts keep working.
            "VOICE", "EFFECTS", "ADVANCED", "MATCH"
        };
        static const int kTabIndex[] = {
            0, 1, 2, 3, 4, 5, 6, 7,
            8, 9,
            0, 3, 5, 8
        };
        const int count = (int) (sizeof (kTabNames) / sizeof (kTabNames[0]));
        for (int i = 0; i < count; ++i)
        {
            if (juce::String (kTabNames[i]).equalsIgnoreCase (wanted))
            {
                gui_->selectTab (kTabIndex[i]);
                break;
            }
        }
    }
}

ErraSynthAudioProcessorEditor::~ErraSynthAudioProcessorEditor()
{
    ERRA_TRACE ("~ErraSynthAudioProcessorEditor enter");

    // drop our reference to the shared look and feel before the children go away
    setLookAndFeel (nullptr);

    ERRA_TRACE ("~ErraSynthAudioProcessorEditor exit");
}

void ErraSynthAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (kBarBg);
}

void ErraSynthAudioProcessorEditor::resized()
{
    // A standalone run restores the size it saved last time before this
    // constructor runs, and juce_StandaloneFilterWindow sizes the window before
    // anything here gets a say, so the size is re-asserted once the peer is up.
    // Only once, though: after that the user's own resize must win.
    static bool s_sized_once = false;
    if (!s_sized_once && isOnDesktop())
    {
        s_sized_once = true;
        const int w = getDesignWidth();
        const int h = getDesignHeight();
        if (getWidth() != w || getHeight() != h)
        {
            if (auto* c = getConstrainer())
                setBoundsConstrained (juce::Rectangle<int> (getX(), getY(), w, h));
            else
                setSize (w, h);
        }
    }

    auto area = getLocalBounds();
    toolbar_.setBounds (area.removeFromTop (kToolbarHeight));
    if (gui_ != nullptr)
    {
        gui_->setBounds (area);
    }
}

void ErraSynthAudioProcessorEditor::updateFullGui()
{
    SynthGuiInterface::updateFullGui();
    toolbar_.refresh();
}
