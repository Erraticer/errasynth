#pragma once
#include "PluginProcessor.h"
#include "full_interface.h"
#include "synth_gui_interface.h"

// A thin strip above Vital's interface carrying the one thing Vital's own UI has
// no notion of: importing a Serum preset. Dragging a file anywhere over the plugin
// works too - nothing else in the interface claims file drops.
class ErraSynthToolbar : public juce::Component,
                         public juce::FileDragAndDropTarget
{
public:
    explicit ErraSynthToolbar (ErraSynthAudioProcessor&);
    ~ErraSynthToolbar() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    void refresh();                       // re-read the preset name / status

private:
    void choosePreset();
    void import (const juce::File&);

    ErraSynthAudioProcessor& proc_;
    juce::TextButton importButton_ { "IMPORT" };
    juce::Label presetLabel_;
    juce::Label statusLabel_;
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::File lastDir_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ErraSynthToolbar)
};

// The plugin editor. Vital's full interface fills everything below the toolbar,
// so every engine feature the engine has (all 794 controls, the wavetable editor,
// 8 LFO editors, the 64-slot modulation matrix, both filters, the FX racks, the
// preset browser) is reachable.
class ErraSynthAudioProcessorEditor : public juce::AudioProcessorEditor,
                                      public SynthGuiInterface
{
public:
    explicit ErraSynthAudioProcessorEditor (ErraSynthAudioProcessor&);
    ~ErraSynthAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    void updateFullGui() override;        // SynthGuiInterface hook

private:
    static constexpr int kToolbarHeight = 34;

    ErraSynthAudioProcessor& proc_;
    ErraSynthToolbar toolbar_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ErraSynthAudioProcessorEditor)
};
