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

    // OpenSynth fork patch ----------------------------------------------------
    // The window size, in logical pixels, and the one place that decides it.
    //
    // Vital lays out from a 1400x1060 design rectangle and scales everything by
    // ratio = (window_width / 1400) * monitor_scale. So the way to get vital's
    // own widgets at their own size - no stretching, no squeezing, hit areas
    // exactly as upstream - is to give it a window that is 1400 logical wide:
    // that makes ratio come out at exactly the monitor scale, which is what
    // vital sees on its own machine too.
    //
    // The height is the problem. 1060 + the 34px toolbar is 1094 logical, while
    // this desktop's logical work area is 1019 tall, so the design height
    // cannot be honoured. Rather than scale everything down to fit (which is
    // what a uniform "fit" scale does, and what made the pages look wrong),
    // the height is simply given whatever the work area has, and the layout
    // takes the shortfall out of the keyboard strip at the bottom - the
    // shortest and least interacted-with band. Width, and so ratio and every
    // widget's size, stays exact.
    static int getDesignWidth()
    {
        const juce::Rectangle<int> work =
            juce::Desktop::getInstance().getDisplays().getTotalBounds (true);

        // Enough room for the design width, capped so a window never opens
        // wider than the screen.
        const int wanted = vital::kDefaultWindowWidth;
        const int room = work.getWidth() - 16;
        return juce::jlimit (900, wanted, juce::jmin (wanted, room));
    }

    static int getDesignHeight()
    {
        const juce::Rectangle<int> work =
            juce::Desktop::getInstance().getDisplays().getTotalBounds (true);
        const int avail = work.getHeight() - kToolbarHeight - 8;
        return juce::jlimit (600, vital::kDefaultWindowHeight + kToolbarHeight, avail);
    }
    // -------------------------------------------------------------------------

    ErraSynthAudioProcessor& proc_;
    ErraSynthToolbar toolbar_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ErraSynthAudioProcessorEditor)
};
