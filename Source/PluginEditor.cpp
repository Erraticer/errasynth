#include "PluginEditor.h"
#include "default_look_and_feel.h"
#include "load_save.h"

// ================= toolbar =================
namespace
{
    // Vital's skin colours, so the strip reads as part of the same instrument
    const juce::Colour kBarBg     { 0xff2c3033 };
    const juce::Colour kBarText   { 0xffdfdfdf };
    const juce::Colour kBarAccent { 0xff1de9b6 };
    const juce::Colour kBarBad    { 0xffff8180 };
}

ErraSynthToolbar::ErraSynthToolbar (ErraSynthAudioProcessor& p) : proc_ (p)
{
    importButton_.setColour (juce::TextButton::buttonColourId, kBarBg.brighter (0.18f));
    importButton_.setColour (juce::TextButton::textColourOffId, kBarAccent);
    importButton_.onClick = [this] { choosePreset(); };
    addAndMakeVisible (importButton_);

    presetLabel_.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    presetLabel_.setColour (juce::Label::textColourId, kBarText);
    presetLabel_.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (presetLabel_);

    statusLabel_.setFont (juce::FontOptions (13.0f));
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
    juce::String filters = "*.fxp;*.SerumPreset;*.vital";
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
            || f.endsWithIgnoreCase (".vital"))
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

    // Vital's interface is laid out for 1400x820; scale it down to whatever the
    // screen can actually show rather than opening a window taller than the display.
    auto work = juce::Desktop::getInstance().getDisplays().getTotalBounds (true);
    const float fitW = (work.getWidth() - 80.0f) / (float) vital::kDefaultWindowWidth;
    const float fitH = (work.getHeight() - kToolbarHeight - 110.0f) / (float) vital::kDefaultWindowHeight;
    const float scale = juce::jlimit (0.5f, 1.0f, juce::jmin (1.0f, fitW, fitH));

    setSize (juce::roundToInt (vital::kDefaultWindowWidth * scale),
             juce::roundToInt (vital::kDefaultWindowHeight * scale) + kToolbarHeight);
}

ErraSynthAudioProcessorEditor::~ErraSynthAudioProcessorEditor()
{
    // drop our reference to the shared look and feel before the children go away
    setLookAndFeel (nullptr);
}

void ErraSynthAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (kBarBg);
}

void ErraSynthAudioProcessorEditor::resized()
{
    auto area = getLocalBounds();
    toolbar_.setBounds (area.removeFromTop (kToolbarHeight));
    if (gui_ != nullptr)
        gui_->setBounds (area);
}

void ErraSynthAudioProcessorEditor::updateFullGui()
{
    SynthGuiInterface::updateFullGui();
    toolbar_.refresh();
}
