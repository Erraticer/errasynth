#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "ControlWidgets.h"
#include "OpenSynthTheme.h"

// ============================================================================
//  Control cells.
//
//  A cell is one labelled control - a knob, a dropdown or a switch - plus a
//  short caption and, for the knob, an editable readout. Panels stack cells;
//  cells know nothing about panel layout.
// ============================================================================
namespace osui
{
    // ---- shared interface ---------------------------------------------------
    //  Lets a panel refresh every control it owns without knowing which kind
    //  each one happens to be.
    class SyncCell
    {
    public:
        virtual ~SyncCell() = default;
        virtual void syncFromEngine() = 0;
    };

    // ---- readable short captions -------------------------------------------
    //  Parameter names are descriptive ("osc_1_distortion_spread") while a
    //  control cell is only about 60px wide. Drop the module prefix and shorten
    //  the words that would otherwise be ellipsised away.
    inline juce::String abbreviateWord (const juce::String& word)
    {
        static const std::pair<const char*, const char*> table[] = {
            { "amount",        "amt"    },
            { "frequency",     "freq"   },
            { "resonance",     "reso"   },
            { "destination",   "dest"   },
            { "distortion",    "dist"   },
            { "interpolation", "interp" },
            { "transpose",     "trans"  },
            { "spectral",      "spec"   },
            { "position",      "pos"    },
            { "power",         "pwr"    },
            { "keytrack",      "keytrk" },
            { "quantize",      "quant"  },
            { "sustain",       "sus"    },
        };

        const auto lower = word.toLowerCase();
        for (const auto& e : table)
            if (lower == e.first)
                return juce::String (e.second);
        return word;
    }

    inline juce::String shortParamName (const std::string& name)
    {
        juce::String full (name);

        // The module's own name comes off the front of a caption, so a cell in
        // the CHORUS panel reads "RATE" rather than "CHORUS RATE". The rule
        // below drops one leading token, which is right for every module whose
        // name is a single word. The frequency shifter's name is two, so it is
        // taken off here and the generic drop is skipped for it - without this
        // its captions read "SHIFTER FEEDBACK" and are ellipsised in the cell.
        const juce::String twoWordPrefix ("frequency_shifter_");
        const bool prefixStripped = full.startsWith (twoWordPrefix);
        if (prefixStripped)
            full = full.substring (twoWordPrefix.length());

        juce::StringArray parts;
        parts.addTokens (full, "_", "");

        // "osc_2_level" drops "osc" and "2"; a bare name like "volume" keeps all
        int first = 0;
        if (prefixStripped)
            first = 0;
        else if (parts.size() > 1 && parts[1].containsOnly ("0123456789"))
            first = 2;
        else if (parts.size() > 1)
            first = 1;

        juce::StringArray rest;
        for (int i = first; i < parts.size(); ++i)
            rest.add (abbreviateWord (parts[i]));

        auto text = rest.joinIntoString (" ");
        if (text.isEmpty())
            text = juce::String (name);
        return text.toUpperCase();
    }

    // ---- one knob with a caption underneath ---------------------------------
    //  SettableTooltipClient is what provides setTooltip(); a bare Component has
    //  no tooltip support of its own.
    class KnobCell : public juce::Component,
                     public SyncCell,
                     public juce::SettableTooltipClient
    {
    public:
        KnobCell (OpenSynthAudioProcessor& proc, const std::string& name,
                  juce::Colour accent, juce::Colour accentTip)
            : knob_ (proc, name, accent, accentTip)
        {
            addAndMakeVisible (knob_);

            caption_.setText (shortParamName (name), juce::dontSendNotification);
            caption_.setJustificationType (juce::Justification::centred);
            caption_.setColour (juce::Label::textColourId, osui::kBodyText);
            caption_.setFont (osui::labelFont (10.0f));
            caption_.setMinimumHorizontalScale (0.5f);
            caption_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (caption_);

            if (const auto* d = detailsFor (name))
                setTooltip (juce::String (d->display_name)
                            + (d->local_description.empty() ? juce::String()
                                                            : juce::String (" - ") + d->local_description));
        }

        void resized() override
        {
            auto r = getLocalBounds();
            caption_.setBounds (r.removeFromBottom (osui::metrics::kKnobLabel));
            knob_.setBounds (r);
        }

        void syncFromEngine() { knob_.syncFromEngine(); }

        ControlKnob& knob() { return knob_; }

    private:
        ControlKnob knob_;
        juce::Label caption_;
    };

    // ---- one dropdown with a caption ---------------------------------------
    class ChoiceCell : public juce::Component, public SyncCell
    {
    public:
        ChoiceCell (OpenSynthAudioProcessor& proc, const std::string& name, juce::Colour accent)
            : choice_ (proc, name, accent)
        {
            addAndMakeVisible (choice_);
            caption_.setText (shortParamName (name), juce::dontSendNotification);
            caption_.setJustificationType (juce::Justification::centredLeft);
            caption_.setColour (juce::Label::textColourId, osui::kBodyText);
            caption_.setFont (osui::labelFont (10.0f));
            caption_.setMinimumHorizontalScale (0.5f);
            caption_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (caption_);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            caption_.setBounds (r.removeFromTop (osui::metrics::kKnobLabel));
            choice_.setBounds (r.reduced (2, 0).withHeight (juce::jmin (22, r.getHeight())));
        }

        void syncFromEngine() { choice_.syncFromEngine(); }

    private:
        ControlChoice choice_;
        juce::Label caption_;
    };

    // ---- one switch with a caption -----------------------------------------
    class SwitchCell : public juce::Component, public SyncCell
    {
    public:
        SwitchCell (OpenSynthAudioProcessor& proc, const std::string& name, juce::Colour accent)
            : sw_ (proc, name, accent)
        {
            addAndMakeVisible (sw_);
            caption_.setText (shortParamName (name), juce::dontSendNotification);
            caption_.setJustificationType (juce::Justification::centred);
            caption_.setColour (juce::Label::textColourId, osui::kBodyText);
            caption_.setFont (osui::labelFont (10.0f));
            caption_.setMinimumHorizontalScale (0.5f);
            caption_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (caption_);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            caption_.setBounds (r.removeFromBottom (osui::metrics::kKnobLabel));
            const int d = juce::jmin (r.getWidth(), r.getHeight(), 26);
            sw_.setBounds (juce::Rectangle<int> (d, d).withCentre (r.getCentre()));
        }

        void syncFromEngine() { sw_.syncFromEngine(); }

    private:
        ControlSwitch sw_;
        juce::Label caption_;
    };
}
