#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "ControlWidgets.h"
#include "ModDrag.h"
#include "ErraSynthTheme.h"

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
                     public moddrag::ModDropTarget,
                     public juce::SettableTooltipClient
    {
    public:
        KnobCell (ErraSynthAudioProcessor& proc, const std::string& name,
                  juce::Colour accent, juce::Colour accentTip)
            : moddrag::ModDropTarget (proc, *this, name, accent),
              knob_ (proc, name, accent, accentTip)
        {
            addAndMakeVisible (knob_);

            // Right-clicking the dial is how a connection is read back, retuned
            // and taken off; the whole cell answers, not just the knob, because
            // the padding around a dial is exactly where a hand lands when it is
            // aiming at the knob.
            knob_.addMouseListener (this, false);
            setChangeHandler ([this] { syncFromEngine(); repaint(); });

            // A dial knows where it is sitting, so a source dropped on it takes
            // the travel that is left rather than a fixed amount. See
            // moddrag::defaultAmount. The base position, not the live one: the
            // readout a modulator is swinging is no place to measure from.
            setAnchor ([this] { return basePosition(); });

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

        // The dock's dim tier: the caption stays, because it is how you know
        // which parameter the small dial is, and the readout goes, because that
        // is what buys the height. See ControlKnob::setCompact.
        void setCompact (bool on)
        {
            knob_.setCompact (on);
        }

        // Hides just the caption, keeping the dial and its readout. Used when
        // two cells are bracketed under one wider caption - the words "TRANS"
        // and "TUNE" would otherwise sit on top of the "PITCH" that replaced
        // them, which is worse than either label alone.
        void setCaptionHidden (bool on)
        {
            caption_.setVisible (! on);
        }

        // The vital trick for the oscillator's distortion dial: the caption
        // names the live distortion type instead of the parameter - "FM 2" for
        // FM from oscillator 2 - because thirteen behaviours behind one "DIST"
        // caption is information the eye never gets. The full name, target
        // included, rides the tooltip. Pass -1 for a cell outside an
        // oscillator, where the FM/RM targets have no meaning.
        void setCaptionFollowsEnum (const std::string& enumParam, int oscIndex = -1)
        {
            enumParam_ = enumParam;
            oscIndex_ = oscIndex;
            syncEnumCaption();
        }

        void syncFromEngine()
        {
            knob_.syncFromEngine();
            syncEnumCaption();

            // Only the connections themselves are cached. Where each band
            // starts is worked out at paint time, from where the dial is at that
            // instant - a band that waited for this 20Hz tick would visibly trail
            // the knob through a drag, and the whole point of the band is that it
            // says what the modulation is doing to the value you can see.
            std::vector<Pending> pending;
            const auto links = processor().modulationLinks();
            for (const auto& link : links)
            {
                if (link.destination != destination())
                    continue;
                pending.push_back ({ moddrag::colourForSource (link.source), link.amount,
                                     link.bipolar, link.bypassed });
            }

            if (pending != pending_)
            {
                pending_ = std::move (pending);
                repaint();
            }
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            if (! pending_.empty())
            {
                // The anchor is the *base* position, not where the dial is this
                // instant: once the live readout landed (see ControlKnob) the
                // dial itself moves with the modulator, and a band drawn from
                // the moving value would chase it around the collar.
                const double anchor = basePosition();

                std::vector<moddrag::ModRing> rings;
                rings.reserve (pending_.size());
                for (const auto& p : pending_)
                    rings.push_back (moddrag::makeModRing (p.colour, anchor, p.amount,
                                                           p.bipolar, p.bypassed));

                // The rectangle drawRotarySlider() was actually given, not the
                // dial component's own bounds. A slider reserves room for its
                // readout before painting, so the two differ by the height of
                // the text box - and computing the collar from the larger
                // rectangle put the bands at a radius intended for a dial that
                // was never drawn, which lands them outside the body. Same call
                // the slider makes, so the two can only agree.
                const auto dial = knob_.getLookAndFeel().getSliderLayout (knob_).sliderBounds
                                + knob_.getPosition();

                const auto sweep = knob_.getRotaryParameters();
                moddrag::paintModulationRing (g, dial,
                                              sweep.startAngleRadians, sweep.endAngleRadians,
                                              rings);
            }

            paintBaseTick (g);
            moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
        }

        // Component is already a MouseListener, so registering the cell on its
        // own dial (above) routes the dial's clicks straight here. The dial keeps
        // its own events - a left drag still turns it - and a menu takes the
        // mouse before any drag could reach the slider.
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                showMenu (this);
        }

        ControlKnob& knob() { return knob_; }

    private:
        // One connection on this knob, minus the part that only the paint can
        // know.
        struct Pending
        {
            juce::Colour colour;
            double amount = 0.0;
            bool bipolar = false;
            bool bypassed = false;

            bool operator== (const Pending& o) const
            {
                return colour == o.colour && amount == o.amount
                    && bipolar == o.bipolar && bypassed == o.bypassed;
            }
            bool operator!= (const Pending& o) const { return ! (*this == o); }
        };

        // 0..1 where the dial's *base* value sits - the same measure
        // defaultAmount() takes, and the one the band is drawn against.
        //
        // Not Slider::getPositionOfValue(): that one is about a linear track and
        // asserts and returns zero on a rotary slider, which reads here as a knob
        // pinned at the bottom - and produces an amount of exactly 1.0 on every
        // drop. Every range in this plugin is linear (setRange with an interval
        // and no skew), so the plain proportion is both correct and honest.
        //
        // The base value, not the live one: once the readout follows the
        // modulators (see ControlKnob) the swinging value is no place to
        // measure a drop or a band from.
        double basePosition() const
        {
            const double lo = knob_.getMinimum();
            const double hi = knob_.getMaximum();
            return hi > lo ? juce::jlimit (0.0, 1.0, (knob_.baseValue() - lo) / (hi - lo)) : 0.0;
        }

        // While a modulator owns the dial, a small tick marks the base value it
        // swings around - the position the readout returns to when the
        // modulator lets go. Mirrors the geometry paintModulationRing resolves
        // from the same slider layout, so the tick sits inside the same collar.
        void paintBaseTick (juce::Graphics& g)
        {
            if (! knob_.modulated())
                return;

            const auto dial = knob_.getLookAndFeel().getSliderLayout (knob_).sliderBounds
                            + knob_.getPosition();
            const float size = juce::jmin ((float) dial.getWidth(), (float) dial.getHeight(), 94.0f);
            if (size < 14.0f)
                return;

            const auto sweep = knob_.getRotaryParameters();
            const float span = sweep.endAngleRadians - sweep.startAngleRadians;
            const float angle = sweep.startAngleRadians + (float) basePosition() * span;
            const auto dir = juce::Point<float> (std::cos (angle), std::sin (angle));

            const float thickness = juce::jmax (2.0f, size * 0.052f);
            const float arcRadius = size * 0.5f - thickness * 0.5f;
            const auto centre = dial.getCentre().toFloat();
            const float r0 = arcRadius - thickness * 1.4f;
            const float r1 = arcRadius + thickness * 0.4f;

            juce::Path tick;
            tick.startNewSubPath (centre + dir * r0);
            tick.lineTo (centre + dir * r1);
            g.setColour (juce::Colours::white.withAlpha (0.85f));
            g.strokePath (tick, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
        }

        ControlKnob knob_;
        juce::Label caption_;
        std::vector<Pending> pending_;

        // The enum parameter the caption echoes, and its last shown value so
        // the 20 Hz poll only touches the label on a real change.
        std::string enumParam_;
        int oscIndex_ = -1;
        int enumValue_ = -1;

        void syncEnumCaption()
        {
            if (enumParam_.empty())
                return;

            const int value = juce::roundToInt (engineRawValue (processor(), enumParam_));
            if (value == enumValue_)
                return;
            enumValue_ = value;

            const auto* d = detailsFor (enumParam_);
            const int index = d == nullptr ? value : juce::roundToInt (value - d->min);
            const juce::String text = distortionShortName (index, oscIndex_);
            if (text.isNotEmpty())
                caption_.setText (text, juce::dontSendNotification);

            // The tooltip carries the full name so the short caption never has
            // to; "FM 2" alone says nothing about what the dial does.
            if (d != nullptr && d->string_lookup != nullptr
                && index >= 0 && index < labelCount (*d))
            {
                const juce::String full = juce::String (d->string_lookup[index])
                                              .replace ("Osc", "OSC")
                                              .replace ("Sample", "SAMPLE");
                setTooltip (juce::String (d->display_name) + ":  " + full
                            + (d->local_description.empty()
                                   ? juce::String()
                                   : juce::String (" - ") + juce::String (d->local_description)));
            }
        }

        // Four characters is what a train cell's caption fits. The FM/RM slots
        // point at the target oscillator the way vital's own labels do: the A
        // slots take the "next" osc, the B slots the one after that, both
        // wrapping inside the three.
        static juce::String distortionShortName (int type, int oscIndex)
        {
            static const char* kShort[13] = {
                "NONE", "SYNC", "FORM", "QNT", "BND", "SQZ", "PLS",
                "FM", "FM", "FMS", "RM", "RM", "RMS",
            };
            if (type < 0 || type > 12)
                return juce::String();

            juce::String text = kShort[type];
            if (oscIndex >= 0 && (type == 7 || type == 8 || type == 10 || type == 11))
            {
                const int first = oscIndex == 0 ? 1 : 0;
                const int second = oscIndex == 1 ? 2 : first + 1;
                const int target = (type == 7 || type == 10) ? first : second;
                return text + " " + juce::String (1 + target);
            }
            return text;
        }
    };
    // ---- one dropdown with a caption ---------------------------------------
    class ChoiceCell : public juce::Component, public SyncCell, public moddrag::ModDropTarget
    {
    public:
        ChoiceCell (ErraSynthAudioProcessor& proc, const std::string& name, juce::Colour accent)
            : moddrag::ModDropTarget (proc, *this, name, accent),
              choice_ (proc, name, accent)
        {
            addAndMakeVisible (choice_);
            choice_.addMouseListener (this, false);
            setChangeHandler ([this] { syncFromEngine(); repaint(); });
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

            // A caption sits under its control, the same as a knob's and a
            // switch's. On a page a choice's caption goes above it, where a tall
            // row reads the line as a header for the box beneath; in the dock's
            // dim band six cells share one 30px row, and a cell whose caption is
            // on the other side of its control from its neighbour's caption reads
            // as a mistake rather than as a header.
            if (compact_)
                caption_.setBounds (r.removeFromBottom (osui::metrics::kKnobLabel));
            else
                caption_.setBounds (r.removeFromTop (osui::metrics::kKnobLabel));

            // Capped rather than filled. A group of two dropdowns on a page
            // that is now a full width wide would otherwise give each one 500px
            // of box to hold the word "Analog", and the pair would read as two
            // empty bars instead of two choices.
            constexpr int kChoiceMaxW = 240;
            choice_.setBounds (r.reduced (2, 0)
                                .withHeight (juce::jmin (22, r.getHeight()))
                                .withWidth (juce::jmin (kChoiceMaxW, r.getWidth() - 4)));
        }

        // The dock's dim tier. Nothing comes out of the cell here - a dropdown has
        // no dial to lose - so the only thing that changes is which edge its
        // caption hangs off.
        void setCompact (bool on)
        {
            if (on == compact_)
                return;

            compact_ = on;
            resized();
        }

        void syncFromEngine() { choice_.syncFromEngine(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                showMenu (this);
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
        }

    private:
        ControlChoice choice_;
        juce::Label caption_;
        bool compact_ = false;
    };

    // ---- one switch with a caption -----------------------------------------
    class SwitchCell : public juce::Component, public SyncCell, public moddrag::ModDropTarget
    {
    public:
        SwitchCell (ErraSynthAudioProcessor& proc, const std::string& name, juce::Colour accent)
            : moddrag::ModDropTarget (proc, *this, name, accent),
              sw_ (proc, name, accent)
        {
            addAndMakeVisible (sw_);
            sw_.addMouseListener (this, false);
            setChangeHandler ([this] { syncFromEngine(); repaint(); });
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

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                showMenu (this);
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
        }

    private:
        ControlSwitch sw_;
        juce::Label caption_;
    };
}
