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
            { "voices",        "vc"     },
            { "range",         "rng"    },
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

        // "transpose_quantize" is a *switch* that snaps TRANSPOSE to semitones,
        // not a pitch control of its own. Abbreviating it by the usual rule
        // gives "TRANS QUANT" -> "TRANS ...", and the oscillator's primary row
        // already shows a "PITCH" bracket for the real transpose; two cells both
        // reading as some kind of transpose is the confusion this avoids. The
        // quantiser is the half that distinguishes it, so that half leads.
        if (full.endsWith ("transpose_quantize"))
            return "QUANT";

        // The module's own name comes off the front of a caption, so a cell in
        // the CHORUS panel reads "RATE" rather than "CHORUS RATE". The rule
        // below drops one leading token, which is right for every module whose
        // name is a single word. A module whose name is two words has to be
        // taken off here as a whole, because the generic rule would drop only
        // the first word and leave the second glued to the parameter:
        //   frequency_shifter_feedback -> "SHIFTER FEEDBACK" (should be FEEDBACK)
        //   filter_fx_style            -> "FX STYLE"         (should be STYLE)
        // Both were ellipsised or run together in a narrow cell. The list is a
        // plain prefix test rather than a lookup so adding a module costs one
        // string, not a branch.
        static constexpr const char* kTwoWordModulePrefixes[] = {
            "frequency_shifter_",
            "filter_fx_",
        };

        const juce::String twoWordPrefix ([] (const juce::String& s)
        {
            for (const char* p : kTwoWordModulePrefixes)
                if (s.startsWith (p))
                    return juce::String (p);
            return juce::String();
        } (full));
        const bool prefixStripped = twoWordPrefix.isNotEmpty();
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

        // Three oscillator parameters share the word "UNISON" as their first
        // token: unison_voices, unison_detune and unison_detune_*. A cell is
        // narrow enough that all three used to read "UNISON ..." - the same
        // caption for three different controls, which is worse than a short one.
        // "UNISON" is the group name and the chip above already says it, so it
        // is dropped and the distinguishing word leads instead:
        //   UNISON VOICES        -> VOICES
        //   UNISON DETUNE        -> DETUNE
        //   UNISON DETUNE POWER  -> DETUNE PWR
        // Tokens are compared as they come out of abbreviateWord, which lower-
        // cases nothing (the table is matched case-insensitively but its own
        // replacements are already lower case) - so the comparison is against
        // "unison", not "UNISON"; the upper-casing happens at the end.
        if (rest.size() > 1 && rest[0].equalsIgnoreCase ("unison"))
            rest.remove (0);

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
    //
    //  A switch has to *look* like a switch. Vital draws each of these as a
    //  rounded pill carrying "Off"/"On", which is the whole reason its
    //  PORTAMENTO box reads: the three grey controls there are plainly sentences
    //  ("SCALE Off") rather than dials. Drawing only a small LED over a caption
    //  left ours looking like a knob that had failed to load - the same grey
    //  disc as a control in a dim tier - so SCALE / FORCE / LEGATO were read as
    //  broken knobs instead of as switches that happened to be off.
    //
    //  The state is therefore drawn twice over: as the pill's fill (the LED it
    //  already had) and as the word in the middle of it. The caption keeps the
    //  parameter's name; the pill says what it is set to. Both are needed,
    //  because neither alone distinguishes the two bugs a reader could be
    //  looking at - "is this a switch?" and "is this switch on?".
    class SwitchCell : public juce::Component, public SyncCell, public moddrag::ModDropTarget
    {
    public:
        SwitchCell (ErraSynthAudioProcessor& proc, const std::string& name, juce::Colour accent)
            : moddrag::ModDropTarget (proc, *this, name, accent),
              accent_ (accent),
              sw_ (proc, name, accent)
        {
            addAndMakeVisible (sw_);
            // The pill is drawn by this cell (paintOverChildren) and so is the
            // click: a hidden child is skipped by JUCE's hit testing, so the
            // button could never receive one and the left button did nothing
            // at all. The button is kept as the state holder and as the single
            // place that writes the engine - its onClick - which mouseUp below
            // drives. See mouseUp for the whole story.
            sw_.setInterceptsMouseClicks (true, false);
            sw_.setVisible (false);
            setChangeHandler ([this] { syncFromEngine(); repaint(); });

            details_ = osui::detailsFor (name);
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
            // Match the knob's footprint so a row of knobs and switches shares
            // one baseline and one height. Vital's pill is a strip rather than a
            // circle, but the row still has to read as one row.
            sw_.setBounds (r);
        }

        void syncFromEngine()
        {
            sw_.syncFromEngine();
            // The label inside the pill is the button's own text, so a state
            // change has to reach the paint - which repaint() above covers.
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                showMenu (this);
        }

        // The left button toggles the switch.
        //
        // It has to be done here rather than by the button: the button is
        // hidden (see the constructor) and JUCE's hit testing skips hidden
        // children, so it can never receive the click that would toggle it.
        // setToggleState with sendNotification runs the button's own
        // notifyClick -> onClick, which is the *only* place the engine is
        // written - a second copy of that logic here would be one more thing
        // to keep in step with syncFromEngine.
        //
        // The two bail-outs are JUCE Button's own: a right click belongs to
        // the modulation menu opened in mouseDown, and a press that is
        // released off the cell (dragged away, or a drop gesture) is not a
        // click. Without the second one, dragging a modulator onto a switch
        // would flip it on the way out.
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() || e.mouseWasDraggedSinceMouseDown()
                || ! getLocalBounds().contains (e.getPosition()))
                return;

            sw_.setToggleState (! sw_.getToggleState(), juce::sendNotification);
            repaint();
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            const bool on = sw_.getToggleState();
            auto r = getLocalBounds();
            r.removeFromBottom (osui::metrics::kKnobLabel);

            // Same strip Vital uses: full cell width, inset so it does not touch
            // its neighbours, and rounded by half its height.
            auto pill = r.reduced (juce::jmax (2, r.getWidth() / 12),
                                   juce::jmax (2, r.getHeight() / 6)).toFloat();
            const float corner = pill.getHeight() * 0.5f;

            juce::Colour fill = on ? accent_ : osui::kArcUnselect;
            const bool hot = dropHot();
            if (hot)
                fill = fill.brighter (0.25f);

            g.setColour (fill.withAlpha (on ? 1.0f : 0.75f));
            g.fillRoundedRectangle (pill, corner);

            g.setColour (on ? accent_.brighter (0.6f) : osui::kBody);
            g.drawRoundedRectangle (pill, corner, 1.2f);

            // The word. Vital's own wording, read off the parameter's label
            // table rather than assumed, so a two-state control with unusual
            // names (view_2d is Off/On, but "midi_track" and friends could
            // differ) still says the right thing.
            const juce::String word = stateWord (on);
            if (word.isNotEmpty())
            {
                g.setColour (on ? osui::kPageBg : osui::kBodyText);
                g.setFont (osui::labelFont (juce::jmin (11.0f, pill.getHeight() * 0.62f)));
                g.drawFittedText (word, pill.toNearestInt(), juce::Justification::centred, 1, 0.6f);
            }

            moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
        }

    private:
        // "Off" / "On" from the parameter's own lookup table, falling back to
        // the numeric state when a table is missing.
        //
        // `string_lookup` is a bare `const std::string*` into a NULL-terminated
        // table rather than a container, so the index is bounds-checked against
        // the parameter's own range before it is dereferenced.
        juce::String stateWord (bool on) const
        {
            const int index = on ? 1 : 0;
            if (details_ != nullptr && details_->string_lookup != nullptr
                && index <= juce::roundToInt (details_->max - details_->min))
                return juce::String (details_->string_lookup[index]);

            return on ? "On" : "Off";
        }

        juce::Colour accent_;
        ControlSwitch sw_;
        juce::Label caption_;
        const vital::ValueDetails* details_ = nullptr;
    };
}
