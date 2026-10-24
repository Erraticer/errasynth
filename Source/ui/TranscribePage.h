#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "PluginProcessor.h"

// ============================================================================
//  TRANSCRIBE — a recording goes in, notes come out.
//
//  What this page replaced, and why
//  --------------------------------
//  It replaced MATCH, which turned a recording into a *patch*: take the audio,
//  find one period of it, install that period as oscillator 0's wavetable and
//  guess an ADSR for it. That engine was faithfully ported from Syntheon's
//  research code - alignment measured at 2.4e-07 against the reference presets,
//  float32 floor - and it still sounded wrong, because the parts being aligned
//  were weak:
//
//    - the wavetable was not synthesised, it was *cut*: one period lifted out of
//      the recording. Chords, pads and anything with a moving spectrum cannot
//      survive that, and upstream labels the routine "VERY BUGGY CODE".
//    - the ADSR was decided by three GRUs that see one loudness curve and no
//      spectrum at all, so "pluck" and "pad" differ only in how fast the level
//      falls.
//
//  Aligning a weak model perfectly still gives you a weak sound. So the feature
//  is gone (tag `match-final-20261024`, archive in D:/errasynth-archive), and
//  what stands here instead produces the thing a recording actually contains:
//  note events.
//
//  What it will be
//  ---------------
//  Spotify Basic Pitch, as ONNX: 226 KB, 36,037 parameters, raw 22.05 kHz audio
//  in, three posteriorgrams out (onset / note / contour), polyphonic and CPU
//  only - measured 13.4 ms per two-second window with the ONNX Runtime already
//  vendored for the old engine. The model and the decoding rules are Apache-2.0.
//  Plan and acceptance criteria: docs/TRANSCRIBE_PLAN.md.
//
//  Three outputs, and they do not have the same limits:
//    EXPORT .mid   the whole performance, pitch bends included
//    TO PATTERN    the visible two bars, into the piano roll. NotePattern holds
//                  256 notes over 768 ticks and Note has no bend field, so this
//                  is a window onto the performance, not a copy of it.
//    DRAG OUT      the same .mid, into a DAW
//
//  This file is the P0 skeleton: the page exists, the tab exists, the build is
//  green, and there is no engine behind it yet. P1 puts Basic Pitch behind the
//  control port, P2 builds the panels above.
// ============================================================================

namespace osui
{

class TranscribePage : public juce::Component
{
public:
    explicit TranscribePage (ErraSynthAudioProcessor& p)
        : proc_ (p)
    {
    }

    /** The editor's timer. Nothing to poll yet - the page has no state that
        anything but the user can change. */
    void syncFromEngine() {}

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().reduced (osui::metrics::kGapSection, osui::metrics::kGapSection);

        g.setColour (kHeadingText);
        g.setFont (juce::Font (juce::FontOptions (16.0f)));
        g.drawText ("TRANSCRIBE", r.removeFromTop (24), juce::Justification::centredLeft);

        g.setColour (kBorder.withAlpha (0.35f));
        g.fillRect (r.removeFromTop (1));
        r.removeFromTop (osui::metrics::kGap);

        g.setColour (kBodyText);
        g.setFont (juce::Font (juce::FontOptions (13.0f)));
        g.drawText ("A recording goes in, notes come out.",
                    r.removeFromTop (20), juce::Justification::centredLeft);

        r.removeFromTop (osui::metrics::kGap);
        g.setColour (kOffText.withAlpha (0.75f));
        g.drawText ("Engine not wired yet - this is the P0 skeleton.",
                    r.removeFromTop (20), juce::Justification::centredLeft);
        g.drawText ("Plan: docs/TRANSCRIBE_PLAN.md",
                    r.removeFromTop (20), juce::Justification::centredLeft);
    }

private:
    //  proc_ is unused until P1. Held in the constructor so every call site that
    //  builds a page with the processor does not have to be found again then.
    [[maybe_unused]] ErraSynthAudioProcessor& proc_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TranscribePage)
};

} // namespace osui
