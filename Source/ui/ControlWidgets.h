#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <functional>
#include <string>
#include "PluginProcessor.h"
#include "VoiceCounts.h"
#include "UiSettings.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
// The collar a modulation is drawn in, and the geometry that decides where it
// is. One direction only - ModDrag.h does not know about this file.
#include "ModDrag.h"

// ============================================================================
//  Parameter controls for the ErraSynth editor.
//
//  Every control reads and writes the engine directly through
//  ErraSynthAudioProcessor::setControlValue(), so a control added here works
//  even if the parameter was never registered with the host.
//
//  The value shown to the user is generally NOT the value the engine stores:
//  filter_1_cutoff is in semitones (8..136), volume is a linear amplitude
//  (0..7399 "dB") and reverb_decay_time is a signed exponent. Vital expresses
//  those mappings in ValueDetails (value_scale / post_offset / display_multiply
//  / display_invert) and applies them in SynthSlider::getAdjustedValue; the
//  same maths is reproduced below so the numbers here match Vital's to the
//  digit. Skipping it would leave half the panel unreadable.
// ============================================================================
namespace osui
{
    // ---- engine access ------------------------------------------------------

    // Raw value the engine holds - the number setControlValue() expects.
    inline float engineRawValue (ErraSynthAudioProcessor& p, const std::string& name)
    {
        if (p.engine().getControls().count (name) == 0)
            return 0.0f;
        return p.engine().getControls().at (name)->value();
    }

    // What a control is worth *right now*, modulation included.
    //
    // This is the only place a modulator is visible, and the reason a picture
    // built on engineRawValue() sits still while an LFO sweeps the parameter it
    // is attached to: the parameter is not what the modulator changes. See
    // ErraSynthAudioProcessor::drivenControlValue for which readouts it adds up.
    inline float engineDrivenValue (ErraSynthAudioProcessor& p, const std::string& name,
                                    float fallback)
    {
        return p.drivenControlValue (name, fallback);
    }

    inline const vital::ValueDetails* detailsFor (const std::string& name)
    {
        if (! vital::Parameters::isParameter (name))
            return nullptr;
        return &vital::Parameters::getDetails (name);
    }

    // ---- source destinations (vital's semantics, verbatim) ------------------
    //  A source's destination is one of vital::constants::SourceDestination -
    //  filter 1, filter 2, both, the effects chain, or direct out. The train's
    //  filter input chips read and flip the filter bits of these, which is the
    //  same write vital's own filter-section chips make.
    inline bool destinationUsesFilter (int destination, int filterIndex)
    {
        if (filterIndex == 1)
            return destination == (int) vital::constants::kFilter1
                || destination == (int) vital::constants::kDualFilters;
        return destination == (int) vital::constants::kFilter2
            || destination == (int) vital::constants::kDualFilters;
    }

    inline int toggleSourceDestination (int destination, int filterIndex, bool on)
    {
        const int f1 = (int) vital::constants::kFilter1;
        const int f2 = (int) vital::constants::kFilter2;
        const int dual = (int) vital::constants::kDualFilters;
        const int fx = (int) vital::constants::kEffects;

        if (filterIndex == 1)
        {
            if (on)
                return destination == f2 ? dual : f1;
            if (destination == dual)
                return f2;
            if (destination == f1)
                return fx;
        }
        else
        {
            if (on)
                return destination == f1 ? dual : f2;
            if (destination == dual)
                return f1;
            if (destination == f2)
                return fx;
        }
        return destination;
    }

    // ---- value <-> display, mirroring SynthSlider --------------------------

    inline double toDisplayed (double raw, const vital::ValueDetails& d)
    {
        double v = raw;
        switch (d.value_scale)
        {
            case vital::ValueDetails::kQuadratic:  v *= v;                break;
            case vital::ValueDetails::kCubic:      v *= v * v;            break;
            case vital::ValueDetails::kQuartic:    v *= v; v *= v;        break;
            case vital::ValueDetails::kExponential: v = std::pow (2.0, v); break;
            case vital::ValueDetails::kSquareRoot: v = std::sqrt (juce::jmax (v, 0.0)); break;
            default: break;
        }

        v += d.post_offset;
        if (d.display_invert)
            v = 1.0 / v;
        v *= d.display_multiply;
        return v;
    }

    inline double fromDisplayed (double shown, const vital::ValueDetails& d)
    {
        double v = shown;
        v /= d.display_multiply;
        if (d.display_invert)
            v = 1.0 / v;
        v -= d.post_offset;

        switch (d.value_scale)
        {
            case vital::ValueDetails::kQuadratic:  return std::sqrt (juce::jmax (v, 0.0));
            case vital::ValueDetails::kCubic:      return std::pow (juce::jmax (v, 0.0), 1.0 / 3.0);
            case vital::ValueDetails::kQuartic:    return std::sqrt (std::sqrt (juce::jmax (v, 0.0)));
            case vital::ValueDetails::kExponential: return std::log (v) / std::log (2.0);
            case vital::ValueDetails::kSquareRoot: return v * v;
            default: return v;
        }
    }

    // Compact readout. Control cells are narrow, so the text has to stay short:
    // two decimals is as much as fits, and very small values (modulation
    // amounts, phase offsets) get a fourth place rather than rounding to zero.
    inline juce::String formatNumber (double v)
    {
        if (! std::isfinite (v))
            return "-";

        const double a = std::abs (v);
        if (a >= 10000.0) return juce::String (juce::roundToInt (v));
        if (a >= 1000.0)  return juce::String (v, 0);
        if (a >= 100.0)   return juce::String (v, 1);
        if (a >= 1.0)     return juce::String (v, 2);
        if (a >= 0.01)    return juce::String (v, 3);
        if (a >= 0.0005)  return juce::String (v, 4);
        return juce::String ("0");     // too small to matter, and it fits
    }

    // A readout cell is about 46px wide, so "80.00 semitones" has to become
    // "80.00 st" or it turns into an ellipsis and stops being a readout.
    inline juce::String shortenUnits (const juce::String& units)
    {
        const auto trimmed = units.trim();
        if (trimmed == "semitones") return "st";
        if (trimmed == "secs")      return "s";
        if (trimmed == "voices")    return "v";
        if (trimmed == "cents")     return "ct";
        if (trimmed == "degrees")   return "deg";
        return trimmed;
    }

    // ---- control classification --------------------------------------------
    //  ValueDetails has no "kind" field - Vital decides per control when it
    //  builds each section by hand. These two rules cover all 772 of ours:
    //  anything with a label table is discrete, and a 2-entry table is a switch.

    inline bool isSwitch (const vital::ValueDetails& d)
    {
        return d.string_lookup != nullptr && (d.max - d.min) <= 1.0f;
    }

    inline bool isChoice (const vital::ValueDetails& d)
    {
        return d.string_lookup != nullptr && (d.max - d.min) > 1.0f;
    }

    inline int labelCount (const vital::ValueDetails& d)
    {
        return (int) std::round (d.max - d.min) + 1;
    }

    // ---- oscillator routing labels ------------------------------------------
    //
    //  `osc_N_distortion_type`'s table is one list shared by all three
    //  oscillators (synth_parameters.cpp:732 hands the same
    //  strings::kPhaseDistortionNames to every group), and its four FM/RM slots
    //  are named after the *enum* - "FM<-OscA" / "FM<-OscB" (strings.h:316-325,
    //  matching kFmOscillatorA / kFmOscillatorB in synth_oscillator.h:116-131).
    //
    //  The engine does not route them by that name. producers_module.h:47-53
    //  binds each oscillator's A slot to "the first oscillator that is not me"
    //  and its B slot to "the second", so the A slot is OSC2 on the first
    //  column, OSC1 on the second, OSC1 on the third. Reading the shared table
    //  straight made all three columns offer the same two words for three
    //  different sources - which is exactly what it looked like: every
    //  oscillator being fed from "OSC A" and "OSC B".
    //
    //  Vital never shows the shared name; its own menu appends the real target
    //  as a suffix (oscillator_section.cpp:144-152, getDistortionSuffix). The
    //  fork's UI had no equivalent step, so it is added here rather than in the
    //  table - the table is also what ControlServer's label lookup writes back
    //  through, and renaming it would break every script that sets a
    //  distortion_type by name.
    inline int oscillatorModulationTarget (int slot, int oscIndex)
    {
        //  slot 0 = the A slots (kFmOscillatorA / kRmOscillatorA),
        //  slot 1 = the B slots. 0-based, the same as oscIndex.
        const int first = oscIndex == 0 ? 1 : 0;
        const int second = oscIndex == 1 ? 2 : first + 1;
        return slot == 0 ? first : second;
    }

    //  "osc_2_distortion_type" -> 1. -1 for every other parameter, which is how
    //  the caller knows the FM/RM targets do not apply.
    inline int oscIndexFromParamName (const std::string& paramName)
    {
        if (paramName.size() < 5 || paramName.compare (0, 4, "osc_") != 0)
            return -1;
        const char digit = paramName[4];
        return (digit >= '1' && digit <= '3') ? digit - '1' : -1;
    }

    //  The text a dropdown item shows for `paramName`'s choice `index`.
    //  Identical to the engine's table everywhere except the four slots whose
    //  target depends on which oscillator's menu is open.
    inline juce::String enumLabelText (const vital::ValueDetails& details,
                                      const std::string& paramName, int index)
    {
        if (details.string_lookup == nullptr)
            return juce::String (index);

        const juce::String label (details.string_lookup[index]);

        //  Only the oscillator's distortion table has FM/RM sources, and the
        //  shared table is not the only choice list an `osc_` parameter can
        //  carry (`osc_1_spectral_morph_type` has twelve entries of its own) -
        //  so both halves of the name have to be checked before an index means
        //  anything.
        if (! juce::String (paramName).endsWith ("distortion_type"))
            return label;

        const int osc = oscIndexFromParamName (paramName);
        if (osc < 0)
            return label;

        //  Tested as numbers, not as the words in the table, so renaming a
        //  label cannot silently drop one of the four.
        int slot = -1;
        if (index == 7 || index == 10)       slot = 0;      // kFmOscillatorA, kRmOscillatorA
        else if (index == 8 || index == 11)  slot = 1;      // kFmOscillatorB, kRmOscillatorB
        else return label;

        //  "FM<-OscA" -> "FM<-Osc2": keep the table's own prefix, which is the
        //  only place that says FM or RM, and replace just the source letter.
        //  Same width as before, so nothing has to be re-measured for the
        //  110px box a module column gives a dropdown.
        return label.upToLastOccurrenceOf ("Osc", false, false)
                 + "Osc" + juce::String (1 + oscillatorModulationTarget (slot, osc));
    }

    // ---- readout that fits its cell -----------------------------------------
    //
    //  A readout is only a readout if it fits. "0.0010 s" does not fit a knob's
    //  62px readout box, so JUCE ellipsised it to "0.00..." and the reader could
    //  not tell a 1ms glide from an off switch.
    //
    //  Widening the box is not available: the box is already clamped to the
    //  cell, and the cell width is set by the layout (five GLIDE controls across
    //  a 205px card). Vital solves it the other way round - its SynthSlider
    //  truncates the formatted string to a five-character budget
    //  (kDefaultFormatLength, synth_slider.cpp:663) - which is why vital's own
    //  PORTAMENTO reads "0.000 secs" for that same default.
    //
    //  Truncating mid-number, however, is how "0.0010" becomes "0.000": a real
    //  glide that reads as zero. The budget here is therefore spent in order of
    //  what may be lost - significant digits first, then the unit, and never the
    //  magnitude - because a readout that rounds a live control to "0" is worse
    //  than one that omits its unit.
    //
    //  `number` arrives already formatted by formatNumber, which emits the same
    //  number of characters for every value of the same magnitude. So one
    //  candidate per magnitude boundary is enough to find the shortest honest
    //  form, and the search is over decimals rather than over characters.
    inline juce::String fitToCell (double shown, const juce::String& units, int numberBudget)
    {
        auto compose = [&] (const juce::String& n)
        {
            return units.isEmpty() ? n : n + " " + units;
        };

        // Try the number at decreasing precision. Stop before the value would
        // print as a bare zero - that is the one result that misleads.
        const juce::String full = formatNumber (shown);
        if ((int) full.length() <= numberBudget)
            return compose (full);

        const int dot = full.indexOfChar ('.');
        const int fracDigits = dot < 0 ? 0 : full.length() - dot - 1;
        for (int keep = fracDigits - 1; keep >= 1; --keep)
        {
            const juce::String shorter (shown, keep);
            if (shorter == "0" || shorter == "-0")
                break;
            if ((int) shorter.length() <= numberBudget)
                return compose (shorter);
        }

        // No precision left that still reads truthfully. Keep the number whole
        // and drop the unit instead - the parameter's name is right underneath,
        // so "0.001" under "TIME" is unambiguous whereas "0.0 s" is not.
        if ((int) full.length() <= numberBudget + 2)
            return full;

        // Even the full number is too long (five integer digits or more): no
        // unit can help, so give the length back to the number.
        return full.substring (0, juce::jmax (1, numberBudget));
    }

    // ---- knob ---------------------------------------------------------------

    class ControlKnob : public juce::Slider
    {
    public:
        // The accent arrives as a *handle*, not as a resolved colour.
        //
        // Two separate reasons, and both have to hold. `accent_` is read by
        // paint() for the arc and for the collar, so a resolved copy would
        // freeze the dial at the table it was born with. And the three Slider
        // ColourIds below are the kind of colour a Component *stores* -
        // findColour() returns the stored value and only falls back to the
        // LookAndFeel when it has none - so they need writing down as slots
        // (`skinColour`) to be reachable at all. Resolving here would have left
        // the arc and the readout as the two things in this window the designer
        // could not touch.
        ControlKnob (ErraSynthAudioProcessor& p, const std::string& name,
                     ostheme::ThemeColour accent, ostheme::ThemeColour accentTip)
            : proc_ (p), name_ (name)
        {
            details_ = detailsFor (name);
            // The chorus graph counts delay pairs. Keep its units local to this
            // dial; Vital's generic display multiplier counts individual taps.
            if (name == "chorus_voices" && details_ != nullptr)
            {
                static const auto pairs = [] (vital::ValueDetails d)
                {
                    d.display_multiply = 1.0f;
                    d.display_name = "Chorus Voice Pairs";
                    return d;
                } (*details_);
                details_ = &pairs;
                setMouseDragSensitivity (120);
            }
            accent_ = accent;

            setSliderStyle (juce::Slider::RotaryVerticalDrag);
            // Read-only on purpose: the box is the *display*, and typing a value
            // happens in the floating entry plate (see ValueEntry.h) rather than
            // in JUCE's own 12px-high label editor. A read-only label does not
            // start an editor on a click, and it still reports a double-click to
            // its mouse listeners - which is how the plate is asked for.
            setTextBoxStyle (juce::Slider::TextBoxBelow, true, kReadoutBoxWidth, osui::metrics::kKnobValue);
            // JUCE's own "double-click returns to default" is off: double-click
            // is the typed-value gesture now (2026-11-09), and with this on the
            // plate would open over a value the gesture had already reset. The
            // way back to default is the plate's bottom line, or Reset in the
            // modulation menu.
            setDoubleClickReturnValue (false, details_ ? details_->default_value : 0.0);
            ostheme::skinColour (*this, juce::Slider::rotarySliderFillColourId, accent);
            ostheme::skinColour (*this, juce::Slider::thumbColourId, accentTip);
            setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            ostheme::skinColour (*this, juce::Slider::textBoxTextColourId, osui::kHeadingText);
            ostheme::skinColour (*this, juce::Slider::textBoxHighlightColourId, accent, 0.35f);
            setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);

            if (details_ != nullptr)
                setRange ((double) details_->min, (double) details_->max, (name == "chorus_voices" || erra::voices::isUnison (name)) ? 1.0 : 0.0);

            textFromValueFunction = [this] (double raw) { return displayText (raw); };
            valueFromTextFunction = [this] (const juce::String& t) { return parseText (t); };

            onValueChange = [this]
            {
                if (syncing_ || details_ == nullptr)
                    return;
                proc_.setControlValue (name_, (vital::mono_float) getValue());
            };

            syncFromEngine();

            // setTextBoxStyle() builds the readout while textFromValueFunction is
            // still null, so the label starts out in JUCE's default format (seven
            // decimals). Refresh it once now that the formatter is in place -
            // syncFromEngine() will not have done it, because the engine value
            // usually already equals the slider's.
            //
            // This pass is not enough on its own: getWidth() is still 0 here, and
            // displayText() budgets its characters from the width it was given. So
            // the label is formatted here against an empty box and keeps the
            // number but loses the unit ("80.00" where the cell has room for
            // "80.00 st"). resized() below is where the real width arrives.
            updateText();
        }

        // The readout is fitted to the cell, and the cell is only known once JUCE
        // lays the control out - so the formatting has to be redone here.
        //
        // Without this, a readout is only ever correct if something else happens
        // to re-run updateText() at a moment when getWidth() is real, and the
        // only thing that does is syncFromEngine()'s value-changed branch. A knob
        // whose engine value never changes after construction therefore keeps the
        // unit-less text it was born with: on the FX page EQ's unselected BAND
        // CUTOFF read "80.00" while DIST's endlessly-polled DRIVE read "8.00 st",
        // which is the same formatter giving two answers for the same reason.
        void resized() override
        {
            juce::Slider::resized();
            hookReadoutBox();
            updateText();
        }

        const std::string& paramName() const { return name_; }

        void syncFromEngine (bool baseOnly = false)
        {
            const bool pairs = name_ == "chorus_voices";
            float raw = engineRawValue (proc_, name_);
            // getNextNumVoicePairs truncates fractional host values. Never
            // write the effective count back during display synchronisation.
            if (pairs) raw = (float) erra::voices::chorusPairs (raw);
            const bool unison = erra::voices::isUnison (name_);
            baseValue_ = unison ? erra::voices::unison (raw) : raw;

            // What the modulators have made it worth *right now*. While a hand
            // is on the dial the base value is shown - the user is setting it,
            // not watching it - and the tick after release hands the display
            // back to the engine. This is the whole of the "modulation feedback"
            // ask: the dial and its readout follow what the sound does, and the
            // base tick painted by KnobCell says where they will settle.
            //
            // No range guard is needed here: an unmodulated control's readout is
            // gated inside drivenControlValue(), which returns `raw` itself in
            // that case, so a readout that cannot be resolved can no longer pull
            // the dial off its value.
            float shown = raw;
            if (! baseOnly && ! pairs && ! isMouseButtonDown())
                shown = engineDrivenValue (proc_, name_, raw);
            if (unison) shown = erra::voices::unison (shown);
            const bool live = std::abs (shown - baseValue_) > 1.0e-5f;

            if ((baseOnly ? (double) shown != getValue() : std::abs ((double) shown - getValue()) >= 1.0e-5)
                || live != live_)
            {
                syncing_ = true;
                setValue ((double) shown, juce::dontSendNotification);
                syncing_ = false;
                // The readout has to follow even when the value rounds to the
                // same text - except while the entry plate is open, where
                // rewriting the field would eat what is being typed. Only the
                // text is held: the dial keeps following the modulation, so the
                // user can still see what the sound is doing.
                if (! editing_)
                    updateText();
                repaint();
            }
            live_ = live;
        }

        // The un-modulated value the engine holds - where the dial settles when
        // the modulators let go, and what a modulation band is measured against.
        float baseValue() const { return baseValue_; }
        bool modulated() const { return live_; }

        // Handed back as the handle, so a caller that keeps it keeps following
        // the slot. Callers that want a colour for right now get one for free
        // (ThemeColour converts), and that is the correct reading of "accent" at
        // a call site: the colour as of this moment.
        ostheme::ThemeColour accent() const { return accent_; }

        // A dial with no readout box under it, for the dock's dim tier.
        //
        // The tier exists because a modulation source has more parameters than a
        // block has room for full cells, and the ones it has no room for are still
        // real: an envelope's attack power shapes an attack you can hear. What a
        // 30px cell cannot hold is the number as well as the dial, and the number
        // is the half to drop - it is in the tooltip, it appears the instant the
        // control is touched, and the dial's own position says most of it.
        //
        // NoTextBox rather than hiding a text box, because it is the LookAndFeel
        // that decides where the dial goes and it reads the text box position to
        // decide - so giving the whole cell to the dial and telling the layout
        // there is no readout are the same act, and ControlCells.h computes the
        // modulation ring from that same call rather than from its own guess. Two
        // places deriving the dial's rectangle is what put a ring outside the dial
        // twice already.
        void setCompact (bool on)
        {
            if (on == compact_)
                return;

            compact_ = on;
            applyReadoutStyle();
        }

        bool isCompact() const { return compact_; }

        // The readout box, gone - without the dock's "compact" meaning, which is
        // about the cell a dial is in rather than about the box.
        //
        // They are the same act on the inside - NoTextBox hands the whole cell
        // to the dial (see setCompact) - and must not be the same flag, because
        // the two owners are different: the dock's dim tier says "this cell is
        // too small for a number", and the train says "the number lives in the
        // floating readout instead" (see KnobCell::setFloatingReadout). A single
        // flag would have one of them turn the other's mode off.
        void setReadoutHidden (bool on)
        {
            if (on == readoutHidden_)
                return;

            readoutHidden_ = on;
            applyReadoutStyle();
        }

        bool isReadoutHidden() const { return readoutHidden_; }

        // The number as the box would have shown it, for the readout that
        // floats. Same call the box makes, so the two cannot drift: whatever the
        // text box said before it was hidden is what the bubble says now.
        //
        // Not const, because Slider::getTextFromValue is not, and reading
        // `knob_.readoutText()` in a paint path would otherwise need a const_cast
        // at every call site.
        juce::String readoutText() { return getTextFromValue (getValue()); }

        //  For hosts that draw the reading themselves in a box of their own: the
        //  text has to be budgeted against that box, not against this slider's.
        juce::String readoutTextFor (int widthPx) { return displayText (getValue(), widthPx); }

        // ---- the typed-value plate ------------------------------------------
        //  What the floating entry plate (ValueEntry.h) needs from this control.
        //  Assembled by the cell, which owns the geometry and the double-click;
        //  nothing in this class knows the plate exists.
        //
        //  Text rather than a number on the way in, deliberately: what the user
        //  typed may carry a unit ("50%") or want the ramp that only parseText
        //  knows about, and one parser for both the plate and JUCE's own text
        //  path is what keeps them from disagreeing.
        juce::String entryName() const
        {
            return details_ != nullptr ? juce::String (details_->display_name)
                                       : juce::String (name_);
        }

        juce::String entryUnits() const
        {
            return details_ != nullptr ? juce::String (details_->display_units) : juce::String();
        }

        // kIndexed and the labelled parameters are the two that cannot hold a
        // fraction - the same test the wheel makes, for the same reason.
        bool entryWholeUnits() const
        {
            return details_ != nullptr
                && (details_->value_scale == vital::ValueDetails::kIndexed
                    || details_->string_lookup != nullptr);
        }

        // The field's starting text: displayed units, and enough decimals to be
        // worth editing. Nothing is shortened - the plate has room, unlike the
        // 12px box under the dial.
        juce::String entryText() const
        {
            if (details_ == nullptr)
                return formatNumber (getValue());

            const double shown = toDisplayed (getValue(), *details_);
            if (entryWholeUnits())
                return juce::String (juce::roundToInt (shown));

            const double a = std::abs (shown);
            const int dec = a >= 1000.0 ? 1 : (a >= 10.0 ? 2 : 3);
            return juce::String (shown, dec);
        }

        juce::String entryRange() const
        {
            if (details_ == nullptr)
                return {};

            const double a = toDisplayed (details_->min, *details_);
            const double b = toDisplayed (details_->max, *details_);
            const int dec = entryWholeUnits() ? 0
                                              : (std::abs (juce::jmax (a, b)) >= 10.0 ? 1 : 2);

            // jmin/jmax, not a and b: display_invert turns the range inside out
            // (a frequency reads 1/v), and a hint saying "20 kHz - 20 Hz" is
            // worse than no hint.
            auto s = juce::String (juce::jmin (a, b), dec) + " - "
                   + juce::String (juce::jmax (a, b), dec);

            const auto u = shortenUnits (juce::String (details_->display_units));
            if (u.isNotEmpty())
                s += " " + u;
            return s;
        }

        juce::String entryDefault() const
        {
            if (details_ == nullptr)
                return {};

            const double d = toDisplayed (details_->default_value, *details_);
            auto s = juce::String ("default ")
                   + juce::String (d, entryWholeUnits() ? 0 : (std::abs (d) >= 10.0 ? 1 : 2));

            const auto u = shortenUnits (juce::String (details_->display_units));
            if (u.isNotEmpty())
                s += " " + u;
            return s;
        }

        juce::Colour entryAccent() const { return (juce::Colour) accent_; }

        // Everything the field carries, parsed. parseText already reads "%" and
        // runs fromDisplayed, so a value typed here and a value typed into
        // JUCE's own box land on the same raw number.
        void commitEntryText (const juce::String& text)
        {
            if (details_ == nullptr)
                return;

            double raw = parseText (text);
            if (! std::isfinite (raw))
                return;

            raw = juce::jlimit ((double) details_->min, (double) details_->max, raw);
            if (entryWholeUnits())
                raw = std::round (raw);

            setValue (raw, juce::sendNotificationSync);
            updateText();
            repaint();
        }

        // One arrow key in the plate: the same arithmetic as a wheel notch, so
        // the two gestures cannot disagree about what a step is. Returns the new
        // value in displayed units.
        double stepEntry (double shown, int notches)
        {
            if (details_ == nullptr)
                return shown;

            double raw = fromDisplayed (shown, *details_);
            if (! std::isfinite (raw))
                return shown;

            raw = juce::jlimit ((double) details_->min, (double) details_->max, raw);
            const double span = (double) details_->max - (double) details_->min;

            double next = entryWholeUnits()
                              ? std::round (raw) + (notches > 0 ? 1.0 : -1.0)
                              : raw + (double) notches * kWheelTravelPerNotch * span;

            next = juce::jlimit ((double) details_->min, (double) details_->max, next);
            return toDisplayed (next, *details_);
        }

        void resetToDefault()
        {
            if (details_ == nullptr)
                return;

            setValue ((double) details_->default_value, juce::sendNotificationSync);
            updateText();
            repaint();
        }

        // Held while the plate is up - see syncFromEngine: the text is not
        // rewritten from under the caret, the dial keeps moving regardless.
        void setEditing (bool on)
        {
            if (on == editing_)
                return;

            editing_ = on;
            if (! on)
                updateText();
        }

        bool isEditing() const noexcept { return editing_; }

        // The cell decides what a double-click means; this is only how it gets
        // told that one happened.
        void setEntryRequestHandler (std::function<void()> fn) { entryRequest_ = std::move (fn); }

        // ---- the collar: retuning a connection on the control itself ---------
        //  A connection can already be *seen* on the dial - that is what the
        //  collar is for - but seeing it is not the same as being able to change
        //  it without leaving the control. This is the rest of it: press in the
        //  band and drag up or down and the modulation deepens or shallows.
        //
        //  Vital hands this job to a second, separate knob it floats over the
        //  control. That knob needs a place to live, and here there is none: a
        //  dock cell is 57x34 and already holds a dial and a caption. What there
        //  is instead is a ring of the dial that nothing else is using - the
        //  collar the bands are drawn in - so the gesture goes there.
        //
        //  The decisions are the cell's: it owns the connections, their colours
        //  and the anchor the bands are measured from. What this class owns is
        //  the geometry, because it is the only thing that knows which rectangle
        //  the dial was actually given. So the order is: geometry first (is this
        //  press in the collar at all, and is the dial big enough to have one),
        //  then the cell. A press the collar does not claim is never reported to
        //  the cell, and the dial's own drag is untouched - which is the whole
        //  reason this is not built on intercepting the cell's mouse events.
        // `apply` is told whether the drag is over. While it is not, the cell
        // must hold the amount itself and keep quiet to the change handler - see
        // ModDropTarget::setAmount - and the last call, with `commit` set, is
        // what settles it.
        void setCollarHandlers (std::function<moddrag::CollarHit (float)> probe,
                                std::function<void (int)> hover,
                                std::function<void (int, double, bool)> apply)
        {
            collarProbe_ = std::move (probe);
            collarHover_ = std::move (hover);
            collarApply_ = std::move (apply);
        }

        // One whole unit of amount per this many pixels of drag. Deliberately the
        // same order as the dial's own travel, so the hand does not have to learn
        // a second sensitivity for the same knob.
        float collarPressRadius() const { return collarRadius_; }
        static constexpr float kCollarPixelsPerUnit = 100.0f;

        void mouseDown (const juce::MouseEvent& e) override
        {
            // Where the value stood before this press, so a double-click can put
            // it back: the two presses of a double-click travel a pixel or two,
            // and on a 96-semitone parameter two pixels are four semitones - the
            // plate would open on -4 and look like it had eaten the value.
            //
            // Recorded before the readout-box test below, and only for the first
            // click of a burst: the box forwards its events here as a listener,
            // so a press on the number would otherwise leave this holding the
            // value of some earlier, unrelated press - and the plate would open
            // on that instead of on the number under the cursor.
            if (e.getNumberOfClicks() <= 1)
                valueOnPress_ = getValue();

            // The readout box is read-only now, and it reports its events to this
            // slider as a listener - so without this line a press there would
            // start a drag measured from *the box's* origin, i.e. the dial would
            // jump to whatever angle that corner happens to mean. A press on the
            // number does nothing until it becomes a double-click.
            if (e.eventComponent == readoutBox_)
                return;

            // Left only. A right press in the collar is still the modulation
            // menu, which the cell opens from its own listener.
            if (e.mods.isLeftButtonDown() && claimCollar (e.position))
                return;

            //  The baseline for the step this drag is about to become. Bracketed
            //  here rather than at the first value write so that one sweep is
            //  one undo no matter how many values it produces - which is what
            //  Serum 2 does, measured: 20 short drags stayed 20 steps.
            // Latch Shift at press so releasing it mid-drag cannot jump the value.
            if (e.mods.isShiftDown() && e.mods.isLeftButtonDown() && normalDragDistance_ == 0)
            {
                normalDragDistance_ = getMouseDragSensitivity();
                setMouseDragSensitivity (normalDragDistance_ * 10);
            }
            proc_.beginUndoGesture();
            juce::Slider::mouseDown (e);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            // See mouseDown: a drag that began on the number is not the dial's.
            if (e.eventComponent == readoutBox_)
                return;

            if (collarGrabbed_)
            {
                // Up is deeper, matching the dial underneath and every other
                // knob in the plugin.
                const double amount = juce::jlimit (-1.0, 1.0, collarStart_
                        + (double) (-e.getDistanceFromDragStartY()) / kCollarPixelsPerUnit);
                if (std::abs (amount - collarAmount_) > 1.0e-4)
                {
                    collarAmount_ = amount;
                    if (collarApply_)
                        collarApply_ (collarGrabbedIndex_, amount, false);
                }
                return;
            }

            juce::Slider::mouseDrag (e);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.eventComponent == readoutBox_)
                return;

            if (collarGrabbed_)
            {
                collarGrabbed_ = false;
                if (collarApply_)
                    collarApply_ (collarGrabbedIndex_, collarAmount_, true);
                collarGrabbedIndex_ = -1;
                updateHover (e.position);
                return;
            }

            if (normalDragDistance_ > 0)
            {
                setMouseDragSensitivity (normalDragDistance_);
                normalDragDistance_ = 0;
            }
            juce::Slider::mouseUp (e);

            //  Pairs with the beginUndoGesture() in mouseDown. The two early
            //  returns above (readout box, collar) pair with the early returns
            //  there - neither opens a gesture, so neither closes one.
            proc_.endUndoGesture();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            // The collar is the modulation's: a double-click in the band is a
            // miss aimed at a connection, not a request to type a value.
            moddrag::CollarGeometry geo;
            if (e.eventComponent == this && inCollar (e.position, &geo))
                return;

            // Everything else - the dial, the readout box, the padding around
            // them - is "type this value". The gesture used to reset to default;
            // that moved to the plate's own bottom line and to Reset in the
            // modulation menu (2026-11-09), which is what let one double-click
            // rule cover every numeric control in the editor.
            //
            // The value goes back to where the press found it first. A
            // double-click is two drags that never moved, but JUCE reports a
            // pixel of travel for the second press now and then, and one pixel
            // of a 96-semitone range is two semitones. Undoing it here is what
            // makes the plate open on the number the user was looking at.
            if (valueOnPress_ != getValue())
                setValue (valueOnPress_, juce::sendNotificationSync);

            if (entryRequest_)
                entryRequest_();
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            // A move over the readout box is in the box's coordinates, which
            // would be read as a position on the dial. Nothing there is the
            // collar, and the cursor is the box's own I-beam.
            if (e.eventComponent == readoutBox_)
            {
                setHoverIndex (-1);
                return;
            }

            updateHover (e.position);
            juce::Slider::mouseMove (e);
        }

        void mouseExit (const juce::MouseEvent& e) override
        {
            if (! collarGrabbed_) setHoverIndex (-1);
            juce::Slider::mouseExit (e);
        }

        // ---- the wheel -------------------------------------------------------
        //  A dial under a wheel is the gesture every plugin has and this one did
        //  not. It was not missing, though: juce::Slider has had it all along
        //  (scrollWheelEnabled defaults to true, juce_Slider.cpp:1281), so what
        //  arrived here was *its* arithmetic - 3.5% of the travel per notch,
        //  which on a 128-semitone cutoff is 4.5 semitones a click. This
        //  replaces the arithmetic, not the gesture.
        //
        //  The step is a fraction of the range because ValueDetails has no step
        //  field to walk: min / max / default_value / display_multiply /
        //  value_scale and nothing else (vital/src/common/synth_parameters.h:26).
        //  A fraction is also the right shape for the exponential parameters -
        //  their raw value is a log domain, so 1% of it is 1% in octaves
        //  wherever the dial sits, which is the same reason the drag is 250px
        //  end to end.
        //
        //  Parameters that are a whole number of something take a different
        //  road; see kIndexed below.
        //
        //  Split out of mouseWheelMove so the cell can send a wheel that landed
        //  on its *bar* down the same path: there the dial is at a zero
        //  rectangle and would never see the event (see KnobCell).
        void applyWheel (const juce::MouseWheelDetails& wheel, juce::ModifierKeys mods)
        {
            // A wheel while a button is held is the tail of somebody's drag, not
            // a new gesture - JUCE's own slider declines it for that reason.
            if (! isEnabled() || details_ == nullptr || mods.isAnyMouseButtonDown())
                return;

            // A dial has one axis, so whichever axis the device moved more is the
            // one that was meant. Horizontal counts backwards, as it does in
            // juce_Slider.cpp:1084.
            const double delta = (double) (std::abs (wheel.deltaX) > std::abs (wheel.deltaY)
                                               ? -wheel.deltaX : wheel.deltaY);
            if (std::abs (delta) < 1.0e-7)
                return;

            const double notches = delta / kWheelNotchDelta * (wheel.isReversed ? -1.0 : 1.0);
            const double current = (double) getValue();

            // Two kinds of parameter, two kinds of step.
            //
            // kIndexed is a whole number of something - semitones, voices, an
            // enum slot - and a fraction of one is not a smaller step there, it
            // is no step at all: 1% of transpose's 96-semitone range is 0.96,
            // and the engine rounds that straight back to where it started, so
            // the wheel looks dead. These walk exactly one unit a notch, which
            // is also what the readout is showing.
            //
            // A labelled parameter (string_lookup) is a list for the same
            // reason. KnobCell is only built for the others (ParamPanel.h:93-112
            // picks SwitchCell and ChoiceCell first), so that half is a guard
            // rather than a path.
            const bool wholeUnits = details_->value_scale == vital::ValueDetails::kIndexed
                                 || details_->string_lookup != nullptr;

            const double span = (double) details_->max - (double) details_->min;

            double next;
            if (wholeUnits)
            {
                // Shift has nothing left to divide - one unit already is the
                // smallest step - so only the coarse modifier means anything.
                const bool coarse = mods.isCtrlDown() || mods.isCommandDown();
                const double units = coarse ? 5.0 : 1.0;
                next = std::round (current) + (notches > 0.0 ? units : -units);
            }
            else
            {
                // Shift for fine, Ctrl for coarse. 1% a notch is a hundred
                // notches end to end, which on a 128-semitone cutoff is about
                // 1.3 semitones a click: aimable without feeling sluggish.
                double travel = 1.0;
                if (mods.isShiftDown())                             travel = 0.1;
                else if (mods.isCtrlDown() || mods.isCommandDown())  travel = 5.0;

                next = current + notches * kWheelTravelPerNotch * travel * span;
            }

            next = juce::jlimit ((double) details_->min, (double) details_->max, next);
            if (std::abs (next - current) < 1.0e-9)
                return;

            // A box being typed into has to go, or the number the user is
            // editing sits over a value the wheel just moved. JUCE hides it for
            // the same reason (juce_Slider.cpp:1084-1085).
            hideTextBox (true);

            // Sync, not async: the cell's change handler is what asks the engine
            // and repaints the band, so the wheel has to travel the same road a
            // drag does.
            setValue (next, juce::sendNotificationSync);
            updateText();
            repaint();
        }

        void mouseWheelMove (const juce::MouseEvent& e,
                             const juce::MouseWheelDetails& wheel) override
        {
            // JUCE's own slider guards against the same event arriving twice
            // (juce_Slider.cpp:1071 - "sometimes duplicate wheel events seem to
            // be sent"). Same test, and it also covers the second delivery this
            // dial gets as a mouse listener event for its cell: that arrives with
            // the same eventTime and stops here, so the value moves once.
            if (e.eventTime == lastWheelTime_)
                return;

            lastWheelTime_ = e.eventTime;
            applyWheel (wheel, e.mods);
        }

        // 0.234375 is one notch of a physical wheel as JUCE hands it over:
        // WM_MOUSEWHEEL's +-120 halved and divided by 256
        // (juce_win32_Windowing.cpp:2729-2737). Stating the step per notch,
        // rather than per unit of delta, is what lets a trackpad - which sends a
        // stream of small deltas instead - cover the same distance overall.
        static constexpr double kWheelNotchDelta = 0.234375;

        // Travel per notch as a fraction of the parameter's own range: a
        // hundred notches end to end. JUCE's own 3.5% was too coarse to aim
        // with (4.5 semitones a click on cutoff); 1% is what about 2.5px of
        // drag does, so a notch and a small nudge agree. Indexed parameters
        // ignore this and step by one whole unit.
        static constexpr double kWheelTravelPerNotch = 0.01;

        // How many characters of *number* the box shows.
        //
        // Vital gives these controls five (kDefaultFormatLength,
        // synth_slider.h:239) and counts the unit inside that budget - which is
        // why its own PORTAMENTO reads "0.000 secs" for the default glide.
        //
        // The budget here is measured rather than borrowed, because JUCE clamps
        // the box to the slider's own width (getSliderLayout: `jmin
        // (slider.getTextBoxWidth(), localBounds.getWidth())`): the requested 62
        // is an upper bound, and a cell in a five-across row gets about 41. So
        // the question is not "what did we ask for" but "what will this cell be
        // given", and that is only known at layout time.
        static constexpr int kReadoutBoxWidth = 62;

        // Characters that fit `boxWidth`, at the readout font.
        //
        // The readout label is created with setMinimumHorizontalScale(0.62f)
        // (ErraSynthLookAndFeel.h:183), so JUCE compresses the glyphs before it
        // gives up and draws an ellipsis: the real capacity is roughly
        // boxWidth / (advance * 0.62), not boxWidth / advance. Estimating at the
        // uncompressed advance is what made this budget too small - the
        // oscillator group's 26px cells were told they held three characters,
        // so "100.0%" was pre-trimmed to "100" even though JUCE would have drawn
        // "100%" comfortably.
        //
        // 0.75 is used rather than the full 0.62: it keeps a margin so the last
        // character is not pressed right against the edge, where JUCE switches
        // from compressing to ellipsising.
        static int charsFitting (int boxWidth)
        {
            // 10.5px bold: digits advance about 6.3px, '.', ' ' and unit letters
            // slightly less. 6.2 is the measured average of the strings this
            // formatter actually emits, and 0.75 is the compression we are
            // willing to rely on.
            constexpr double kAdvance = 6.2;
            constexpr double kReliableScale = 0.75;
            return juce::jlimit (3, 10,
                                 (int) ((boxWidth - 6) / (kAdvance * kReliableScale)));
        }

    private:
        // The number under the dial is a child label JUCE builds for us, and it
        // is read-only - so a click on it goes nowhere unless this slider is
        // listening. Found by walking the children rather than by keeping the
        // pointer from setTextBoxStyle, because the LookAndFeel destroys and
        // re-creates the label on every skin change.
        void hookReadoutBox()
        {
            juce::Label* box = nullptr;
            for (auto* c : getChildren())
                if (auto* l = dynamic_cast<juce::Label*> (c))
                {
                    box = l;
                    break;
                }

            if (box == readoutBox_)
                return;

            readoutBox_ = box;
            if (box != nullptr)
            {
                box->addMouseListener (this, false);
                // The only affordance a 12px box can carry: a text cursor. An
                // outline would cost digits, and a tooltip needs a hover dwell
                // the gesture does not have.
                box->setMouseCursor (juce::MouseCursor::IBeamCursor);
            }
        }

        // Re-attached, not remembered: juce_Slider's own lookAndFeelChanged
        // drops the label and builds another, and a stale pointer here would be
        // the label of the previous skin.
        void lookAndFeelChanged() override
        {
            juce::Slider::lookAndFeelChanged();
            hookReadoutBox();
        }

        // The one place that decides whether this dial has a box under it.
        //
        // Two flags feed it - the dock's compact tier and the train's floating
        // readout - and one body means they cannot end up asking for different
        // box geometry. Whichever asked, the answer is the same and it is the
        // whole reason NoTextBox is used rather than a hidden box: it is the
        // LookAndFeel that decides where the dial goes and it reads the text box
        // position to decide, so giving the whole cell to the dial and telling
        // the layout there is no readout are the same act. ControlCells.h
        // computes the modulation ring from that same call rather than from its
        // own guess - two places deriving the dial's rectangle is what put a
        // ring outside the dial twice already.
        void applyReadoutStyle()
        {
            const bool none = compact_ || readoutHidden_;
            setTextBoxStyle (none ? juce::Slider::NoTextBox : juce::Slider::TextBoxBelow,
                             true, none ? 0 : kReadoutBoxWidth,
                             none ? 0 : osui::metrics::kKnobValue);
            updateText();
        }

        //  `widthPx` is the box this text has to live in. The default (-1) asks
        //  the slider, which is right everywhere except a readout bar: there the
        //  dial is hidden, its width is 0, and charsFitting(0) budgets three
        //  characters - so "-100" came out as "-10".
        juce::String displayText (double raw, int widthPx = -1) const
        {
            if (details_ == nullptr)
                return formatNumber (raw);
            const int ownWidth = widthPx > 0 ? widthPx : juce::jmax (0, getWidth());

            const juce::String units = shortenUnits (juce::String (details_->display_units));
            auto shown = toDisplayed (raw, *details_);

            // A "%" unit means the engine stores 0..1 and the user thinks 0..100.
            // One decimal place for all of them, so a row of readouts does not
            // mix "50.00%" with "0%".
            //
            // This used to bypass the budget, on the assumption that "-100.0%"
            // (seven characters) fits every cell in the editor. It does not: the
            // oscillator group lays six cells across a 156px column, so a cell is
            // about 26px and a 12px-high readout holds roughly three characters.
            // The value to lose is the decimal, never the "%" - dropping the sign
            // would turn a percentage into a bare number, and dropping digits
            // would change the reading. So the escalation is
            //   "100.0%" -> "100%" -> "100" (only when even "100%" will not fit)
            // and the plain integer is the last resort rather than the default.
            if (units == "%")
            {
                const int percentBudget =
                    charsFitting (juce::jmin (kReadoutBoxWidth, ownWidth));
                const juce::String withDecimal (shown, 1);
                if (withDecimal.length() + 1 <= percentBudget)
                    return withDecimal + "%";
                const juce::String whole = juce::String (juce::roundToInt (shown));
                if (whole.length() + 1 <= percentBudget)
                    return whole + "%";
                return whole;
            }

            // Everything else is fitted to the cell. See fitToCell: significant
            // digits are given up before the unit, and the magnitude never - so
            // a 1ms glide stays a 1ms glide instead of becoming an ellipsis.
            //
            // The box is clamped to the slider's own width by JUCE's layout, so
            // the budget has to be worked out from that rather than from the 62
            // that was requested. getWidth() is the right source: it is the
            // slider's width, which is exactly what the clamp uses.
            const int boxWidth = juce::jmin (kReadoutBoxWidth, ownWidth);
            const juce::String fitted = fitToCell (shown, units, charsFitting (boxWidth));
            return fitted;
        }

        // Accepts plain numbers, and percentages for 0..1 parameters.
        double parseText (const juce::String& t) const
        {
            auto cleaned = t.trim();
            if (details_ == nullptr)
                return cleaned.getDoubleValue();

            bool percent = cleaned.endsWithChar ('%');
            auto numeric = cleaned.retainCharacters ("0123456789.eE+-");
            const double input = numeric.getDoubleValue();

            if (percent && details_->display_units != "%")
            {
                const double span = details_->max - details_->min;
                return details_->min + span * input * 0.01;
            }

            if (details_->display_units == "%" && ! percent)
                return input * 0.01;

            return fromDisplayed (input, *details_);
        }

        // Whether a point lands in the collar, and where the collar is. Answers
        // the geometry question alone, so the press, the hover and the
        // double-click can all ask it without any of them claiming anything.
        bool inCollar (juce::Point<float> local, moddrag::CollarGeometry* out)
        {
            const auto geo = moddrag::collarOf (
                                 getLookAndFeel().getSliderLayout (*this).sliderBounds);
            if (out != nullptr)
                *out = geo;
            if (! geo.valid || geo.size < moddrag::kCollarMinDialSize)
                return false;

            const float r = (local - geo.centre).getDistanceFromOrigin();
            const float outer = moddrag::collarGrabOuter (geo);
            const float inner = moddrag::collarGrabInner (geo);
            collarRadius_ = r;
            return r <= outer && r >= inner;
        }

        // Where a point sits across the dial's sweep, 0..1. The collar picks a
        // band by angle - lanes are a pixel apart, angles are not - so this is
        // the whole of what the cell gets to decide with.
        //
        // getAngleToPoint, not atan2. JUCE measures a rotary slider's angles
        // from twelve o'clock, clockwise, and this call is the inverse of the
        // getPointOnCircumference that every arc in this project is drawn with.
        // A hand-rolled atan2 here reads a quarter turn out from the band the
        // user is looking at.
        float sweepPosition (const moddrag::CollarGeometry& geo, juce::Point<float> local) const
        {
            const auto sweep = getRotaryParameters();
            const float span = std::abs (sweep.endAngleRadians - sweep.startAngleRadians);
            if (span < 1.0e-4f)
                return 0.0f;

            const float twoPi = juce::MathConstants<float>::twoPi;
            float a = geo.centre.getAngleToPoint (local) - sweep.startAngleRadians;
            a = std::fmod (a + twoPi * 4.0f, twoPi);
            return juce::jlimit (0.0f, 1.0f, a / span);
        }

        bool claimCollar (juce::Point<float> local)
        {
            moddrag::CollarGeometry geo;
            const bool inside = inCollar (local, &geo);

            // Published for the same reason the collar's own geometry is: the
            // band is a couple of pixels wide and whether a press landed in it
            // is not something a screenshot can answer.
            const float r = (local - geo.centre).getDistanceFromOrigin();
            const float sweep01 = inside ? sweepPosition (geo, local) : -1.0f;

            moddrag::CollarHit hit;
            if (inside && collarProbe_ != nullptr)
                hit = collarProbe_ (sweep01);

            moddrag::trace ("collarGrab " + juce::String (name_)
                            + "  size " + juce::String (geo.size, 1)
                            + "  band " + juce::String (moddrag::collarGrabInner (geo), 2)
                            + " " + juce::String (moddrag::collarGrabOuter (geo), 2)
                            + "  r " + juce::String (r, 2)
                            + "  inside " + juce::String (inside ? 1 : 0)
                            + "  sweep " + juce::String (sweep01, 3)
                            + "  hit " + juce::String (hit.index));

            if (! inside || ! hit.found())
                return false;

            setHoverIndex (hit.index);
            collarGrabbed_ = true;
            collarGrabbedIndex_ = hit.index;
            collarStart_ = hit.amount;
            collarAmount_ = hit.amount;
            return true;
        }

        void updateHover (juce::Point<float> local)
        {
            if (collarProbe_ == nullptr || collarGrabbed_)
                return;

            moddrag::CollarGeometry geo;
            int index = -1;
            if (inCollar (local, &geo))
            {
                const auto hit = collarProbe_ (sweepPosition (geo, local));
                if (hit.found())
                    index = hit.index;
            }
            setHoverIndex (index);
        }

        void setHoverIndex (int index)
        {
            if (index == collarHoverIndex_)
                return;

            collarHoverIndex_ = index;
            setMouseCursor (index >= 0 ? juce::MouseCursor::UpDownResizeCursor
                                       : juce::MouseCursor::NormalCursor);
            if (collarHover_)
                collarHover_ (index);
        }

        ErraSynthAudioProcessor& proc_;
        std::string name_;
        const vital::ValueDetails* details_ = nullptr;
        ostheme::ThemeColour accent_;
        bool syncing_ = false;
        bool compact_ = false;
        bool readoutHidden_ = false; // the number lives in the floating readout
        float baseValue_ = 0.0f;     // the engine's own value, modulation excluded
        bool live_ = false;          // a modulator is currently moving the readout
        juce::Time lastWheelTime_;   // see mouseWheelMove: one wheel, one move
        juce::Label* readoutBox_ = nullptr; // the read-only number under the dial
        bool editing_ = false;              // the entry plate is open on this control
        std::function<void()> entryRequest_; // the cell's "open the plate" action
        // The value the first press of a click found, so a double-click can put
        // it back before the plate opens - see mouseDown / mouseDoubleClick.
        int normalDragDistance_ = 0;
        double valueOnPress_ = 0.0;

        std::function<moddrag::CollarHit (float)> collarProbe_;
        std::function<void (int)> collarHover_;       // -1 = nothing under the pointer
        std::function<void (int, double, bool)> collarApply_;
        float collarRadius_ = 0.0f;
        bool collarGrabbed_ = false;
        int collarGrabbedIndex_ = -1;
        int collarHoverIndex_ = -1;
        double collarStart_ = 0.0;    // the amount the grab started from
        double collarAmount_ = 0.0;
    };

    // ---- dropdown -----------------------------------------------------------

    class ControlChoice : public juce::ComboBox
    {
    public:
        ControlChoice (ErraSynthAudioProcessor& p, const std::string& name,
                       ostheme::ThemeColour accent)
            : proc_ (p), name_ (name), accent_ (accent)
        {
            details_ = detailsFor (name);

            const int count = details_ ? labelCount (*details_) : 0;
            for (int i = 0; i < count; ++i)
                addItem (details_ ? enumLabelText (*details_, name_, i) : juce::String (i),
                         i + 1);                  // ComboBox ids are 1-based

            // All four are colours the ComboBox *stores*, so all four are
            // recorded as slots. This is the widest accent surface on the OSC
            // page - it is the "Init" field, and its frame was the largest
            // single stale block in the completeness diff.
            ostheme::skinColour (*this, juce::ComboBox::backgroundColourId, osui::kTextBg);
            ostheme::skinColour (*this, juce::ComboBox::outlineColourId, accent, 0.55f);
            ostheme::skinColour (*this, juce::ComboBox::textColourId, osui::kBodyText);
            ostheme::skinColour (*this, juce::ComboBox::arrowColourId, accent);

            //  Centred, not left. A dropdown holds one short word - "Tempo",
            //  "4/1", "Shelf" - and the stock left justification pinned it to
            //  the box's left edge while the arrow sat at the right one, so a
            //  92px box read as a label with a 39px hole after it. Centred, the
            //  word sits where the eye looks for a value and the arrow is the
            //  only thing at the edge.
            setJustificationType (juce::Justification::centred);

            //  drawComboBox draws the hover face from isMouseOver(); without
            //  this the box only repainted when something else happened to, so
            //  a still dropdown looked dead under the pointer. JUCE repaints a
            //  component on mouse enter/exit when this is set.
            setRepaintsOnMouseActivity (true);

            auto commit = [this]
            {
                if (syncing_ || details_ == nullptr)
                    return;
                const int index = getSelectedId() - 1;
                if (index < 0)
                    return;
                proc_.setControlValue (name_, (vital::mono_float) (details_->min + index));
            };

            if (name_ == "oversampling")
            {
                // JUCE sets the ID now but dispatches onChange later. A timer
                // refresh in between can erase a menu or keyboard selection.
                // Bind only this choice to the ID, with no deferred write that
                // could overtake a later host point. Engine sync uses syncing_.
                struct Selection final : juce::Value::ValueSource
                {
                    juce::var getValue() const override { return id; }
                    void setValue (const juce::var& next) override
                    {
                        if (id == next) return;
                        id = next;
                        if (owner != nullptr) apply();
                        sendChangeMessage (false);
                    }
                    juce::var id { 0 };
                    juce::Component::SafePointer<ControlChoice> owner;
                    std::function<void()> apply;
                };
                auto* selection = new Selection();
                selection->owner = this;
                selection->apply = commit;
                getSelectedIdAsValue().referTo (juce::Value (selection));
                onChange = [] {}; // ChoiceCell can wrap this hook to refresh its dial.
            }
            else
                onChange = commit;

            if (details_ != nullptr)
                accent_ = accent;

            syncFromEngine();
        }

        const std::string& paramName() const { return name_; }

        //  Where this box is, and how many rows it is about to offer.
        //
        //  A ComboBox records nothing about itself, so "the menu's rows are now
        //  22px everywhere" is not checkable by a probe: it cannot find the box
        //  to click. Published from showPopup rather than from resized() because
        //  resized() runs while the row is still being placed, and the menu it
        //  describes is opened later than that.
        void showPopup() override
        {
            if (moddrag::traceEnabled())
                moddrag::trace ("choicebox  param " + juce::String (name_)
                                + "  screen " + getScreenBounds().toString()
                                + "  items " + juce::String (getNumItems()));

            juce::ComboBox::showPopup();
        }

        void syncFromEngine()
        {
            if (details_ == nullptr)
                return;

            const float raw = engineRawValue (proc_, name_);
            const int index = juce::jlimit (0, labelCount (*details_) - 1,
                                            juce::roundToInt (raw - details_->min));

            // A narrow cell can only show part of a word like "Inharmonic", so
            // the tooltip is where the value is always readable. ComboBox already
            // derives from SettableTooltipClient, so nothing extra is needed.
            //
            //  Same resolver as the items themselves, so hovering the box cannot
            //  name a different source than the list did - the shared table would
            //  have said "FM<-OscA" here while the item above it read the target.
            const juce::String label = enumLabelText (*details_, name_, index);
            juce::String full = juce::String (details_->display_name) + ":  " + label;
           #if ! ERRA_FX_ONLY
            if (name_ == "oversampling")
            {
                const int factor = proc_.effectiveOversampling();
                const int mark = proc_.appliedOversampling() != index ? index : -1;
                // Keep the choice itself informative when tooltips are disabled.
                // Item ids and the stored parameter remain the requested setting.
                if (mark != pendingRateItem_)
                {
                    if (pendingRateItem_ >= 0)
                        changeItemText (pendingRateItem_ + 1, enumLabelText (*details_, name_, pendingRateItem_));
                    if (mark >= 0)
                        changeItemText (index + 1, label + "*");
                    pendingRateItem_ = mark;
                }
                const bool zh = UiSettings::get().factLanguage() == "zh";
                if (zh) full = juce::String::fromUTF8 ("过采样  ") + label;
                if (factor > 0 && proc_.audioPrepared())
                    full << (zh ? juce::String::fromUTF8 ("  /  实际 ") : juce::String ("  /  active ")) << factor << "x";
                else
                    full << (zh ? juce::String::fromUTF8 ("  /  音频未就绪") : juce::String ("  /  not prepared"));
                if (mark >= 0)
                {
                    if (zh)
                        full << juce::String::fromUTF8 ("  /  待生效\n停播并松键。等尾音结束后另存并重开工程，确认实际倍数。");
                    else
                        full << "  /  pending (" << proc_.rateWaitReason() << ")\n" << proc_.rateRecovery();
                }
            }
           #endif
            if (getTooltip() != full)
                setTooltip (full);

            if (getSelectedId() == index + 1)
                return;

            syncing_ = true;
            setSelectedId (index + 1, juce::dontSendNotification);
            syncing_ = false;
        }

        ostheme::ThemeColour accent() const { return accent_; }

    private:
        int pendingRateItem_ = -1;
        ErraSynthAudioProcessor& proc_;
        std::string name_;
        const vital::ValueDetails* details_ = nullptr;
        ostheme::ThemeColour accent_;
        bool syncing_ = false;
    };

    // ---- switch -------------------------------------------------------------

    // What an on/off switch is *drawn* as.
    //
    //  A matrix row holds three of these side by side and every one of them is
    //  a two-state parameter, so the only thing that can tell them apart is the
    //  mark. Vital reaches the same conclusion from the other end: its bipolar
    //  is a glyph (paths.h:577-599), its stereo is the literal text "L/R" and
    //  its bypass is a number that becomes an X
    //  (modulation_matrix.cpp:361-372, all three setNoBackground + a text or
    //  shape LookAndFeel). Three identical dots labelled only from the header
    //  row above is what we had, and it is why the columns read as one.
    //
    //  Dot stays the default so the dock and any other caller is unchanged.
    enum class SwitchMark { dot, bipolar, stereo, bypass };

    class ControlSwitch : public juce::Button
    {
    public:
        ControlSwitch (ErraSynthAudioProcessor& p, const std::string& name, ostheme::ThemeColour accent,
                       SwitchMark mark = SwitchMark::dot)
            : juce::Button (name), proc_ (p), name_ (name), accent_ (accent), mark_ (mark)
        {
            details_ = detailsFor (name);
            setClickingTogglesState (true);
            setTooltip (details_ ? juce::String (details_->display_name) : juce::String (name));

            onClick = [this]
            {
                if (syncing_ || details_ == nullptr)
                    return;
                proc_.setControlValue (name_, getToggleState() ? 1.0f : 0.0f);
            };

            syncFromEngine();
        }

        const std::string& paramName() const { return name_; }

        void syncFromEngine()
        {
            const bool on = engineRawValue (proc_, name_) >= 0.5f;
            if (on == getToggleState())
                return;
            syncing_ = true;
            setToggleState (on, juce::dontSendNotification);
            syncing_ = false;
            repaint();
        }

        // Dim when off, module-coloured when on. This is the LED that Vital
        // draws next to a module title - and for the two marked kinds it is the
        // mark itself that carries the meaning.
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const bool on = getToggleState();
            auto r = getLocalBounds().toFloat().reduced (1.0f);

            if (mark_ != SwitchMark::dot)
            {
                paintMark (g, r, on, over || down);
                return;
            }

            paintLamp (g, r, on, accent_, over || down);
        }

        // The lamp a dot switch is drawn as: a light in a socket, not a disc
        // painted on the panel. The recess is what makes the light look like it
        // comes from behind the surface - and it is also why an *off* switch
        // still reads as a control rather than as a smudge: the socket is the
        // control, the light is only its state.
        //
        // Static, and taking its colour rather than reading accent_, because
        // the merged FILTER column draws one of these per module on its own
        // header (ModuleTrain's PairTabs). That header is paint-only - there is
        // no Button behind it - and the alternative was a second transcription
        // of the two lighting primitives below, which is the kind of copy that
        // drifts the moment either side is touched.
        static void paintLamp (juce::Graphics& g, juce::Rectangle<float> area,
                               bool on, juce::Colour accent, bool hot)
        {
            const float radius = juce::jmin (area.getHeight(), area.getWidth()) * 0.5f;
            juce::Rectangle<float> pill (area.getCentreX() - radius, area.getCentreY() - radius,
                                         radius * 2.0f, radius * 2.0f);

            juce::Colour fill = on ? accent : osui::kArcUnselect;
            if (hot)
                fill = fill.brighter (0.25f);

            if (neu::on())
            {
                neu::insetDisc (g, pill.expanded (1.5f),
                                osui::kArcUnselect.darker (0.08f), 0.4f);
                neu::raisedDisc (g, pill.reduced (0.5f), fill.withAlpha (on ? 1.0f : 0.80f), 0.45f);

                if (on)
                {
                    g.setColour (accent.withAlpha (0.35f));
                    g.drawEllipse (pill.expanded (2.5f), 2.0f);
                }
                return;
            }

            g.setColour (fill.withAlpha (on ? 1.0f : 0.75f));
            g.fillEllipse (pill);

            g.setColour (on ? accent.brighter (0.6f) : osui::kBody);
            g.drawEllipse (pill, 1.2f);

            if (on)
            {
                g.setColour (accent.withAlpha (0.35f));
                g.drawEllipse (pill.expanded (2.5f), 2.0f);
            }
        }

        ostheme::ThemeColour accent() const { return accent_; }

    private:
        // The three marked kinds, and the one rule that holds them together:
        // equal ink, not equal boxes. All three draw with the same stroke (0.12
        // of the cell) and all three say "on" the same way - the ink turns
        // accent - but their boxes differ on purpose, by optical size.
        //
        // Until 2026-11-22 they were three different kinds of thing: the bipolar
        // arrows filled the cell, the bypass ring was 0.62 of it, and stereo was
        // three glyphs of 9pt type. The row read as "a big arrow, some small
        // text, a ring" - three unrelated marks rather than three switches of one
        // rank, and stereo in particular was the lightest thing on the line and
        // the only mark that needed its header to be identifiable at all.
        //
        // The first attempt at fixing that drew all three in one 0.62 box, and
        // the screenshot said what the arithmetic did not: it made the bipolar
        // glyph the *lightest* thing in the row instead of the heaviest. A filled
        // arrowhead and a small dot carry less ink than a closed ring of the same
        // box, and a ring reads heavier than a pair of straight lines because it
        // encloses where they point. So the boxes stay a step apart - 1.00 for
        // the arrows, 0.72 for the rails, 0.62 for the ring - which is the
        // optical sizing an icon set does; the stroke is what the eye actually
        // compares across a column, and that is now the same in all three.
        //
        // Stretching any of them to a wide cell would still not work: these are
        // glyphs whose proportions are what makes them readable.
        void paintMark (juce::Graphics& g, juce::Rectangle<float> r, bool on, bool hot)
        {
            const float s = juce::jmin (r.getWidth(), r.getHeight());
            const juce::Colour ink = on ? accent_ : osui::kOffText;
            const juce::Colour lit = hot ? ink.brighter (0.25f) : ink;
            const float stroke = s * 0.12f;
            const float x = r.getCentreX() - s * 0.5f;
            const float y = r.getCentreY() - s * 0.5f;

            if (mark_ == SwitchMark::bipolar)
            {
                // Vital's glyph, from the unit-square path in paths.h:577-599:
                // a dot at the centre with an arrow leaving it both ways. The
                // proportions are its; the arrowheads are drawn here rather than
                // with createStrokeWithArrowheads, because that call's argument
                // order cannot be recovered from the one call site (a JUCE fork
                // can change it and nothing at the call site says which).
                const float cy = y + s * 0.5f;

                g.setColour (lit);
                g.fillEllipse (juce::Rectangle<float> (x + s * 0.4f, y + s * 0.4f,
                                                       s * 0.2f, s * 0.2f));
                g.drawLine (x + s * 0.30f, cy, x + s * 0.22f, cy, stroke);
                g.drawLine (x + s * 0.70f, cy, x + s * 0.78f, cy, stroke);

                const float head = s * 0.20f;
                juce::Path left, right;
                left.startNewSubPath (x + s * 0.02f, cy);
                left.lineTo (x + s * 0.02f + head, cy - head * 0.65f);
                left.lineTo (x + s * 0.02f + head, cy + head * 0.65f);
                left.closeSubPath();
                right.startNewSubPath (x + s * 0.98f, cy);
                right.lineTo (x + s * 0.98f - head, cy - head * 0.65f);
                right.lineTo (x + s * 0.98f - head, cy + head * 0.65f);
                right.closeSubPath();
                g.fillPath (left);
                g.fillPath (right);
                return;
            }

            if (mark_ == SwitchMark::stereo)
            {
                //  Two rails, not two glyphs: L and R separated, which is what the
                //  switch does. They span 0.72 rather than the ring's 0.62 because
                //  two straight lines of the same box hold less ink than a closed
                //  ring - the same optical rule, in the other direction. Without
                //  this mark the column could only be told apart by reading its
                //  header, which is what "L/R" at 9pt amounted to.
                const float b  = s * 0.72f;
                const float bx = r.getCentreX() - b * 0.5f;
                const float by = r.getCentreY() - b * 0.5f;
                const float x0 = bx + b * 0.06f;
                const float x1 = bx + b * 0.94f;

                g.setColour (lit);
                g.drawLine (x0, by + b * 0.30f, x1, by + b * 0.30f, stroke);
                g.drawLine (x0, by + b * 0.70f, x1, by + b * 0.70f, stroke);
                return;
            }

            // Bypass: a stroked circle and slash rather than the U+2298
            // character. Measured on the first build: the character rasterises
            // at this size to 6 accent pixels when on, against 112 for the
            // bipolar arrows - so the on state of this one switch was the
            // faintest thing in the row, which is the opposite of what a mark is
            // for. A stroke of the same weight as the arrows gives all three the
            // same ink.
            const float d = s * 0.62f;
            const auto circle = juce::Rectangle<float> (r.getCentreX() - d * 0.5f,
                                                        r.getCentreY() - d * 0.5f, d, d);
            g.setColour (lit);
            g.drawEllipse (circle, stroke);
            const float k = d * 0.5f * 0.70710678f;    // the rim, at 45 degrees
            g.drawLine (r.getCentreX() - k, r.getCentreY() + k,
                        r.getCentreX() + k, r.getCentreY() - k, stroke);
        }

        ErraSynthAudioProcessor& proc_;
        std::string name_;
        const vital::ValueDetails* details_ = nullptr;
        ostheme::ThemeColour accent_;
        SwitchMark mark_ = SwitchMark::dot;
        bool syncing_ = false;
    };

    // A modulation amount, drawn as the bar Vital draws it.
    //
    //  The matrix row spends its leftover width on this control, which is what
    //  makes the table read as a table rather than as a list with a gap in it
    //  (see MatrixPage::resized). Two things about it are not obvious and both
    //  are load-bearing:
    //
    //  * The amount runs -1..+1 with a default of 0 (synth_parameters.cpp:725),
    //    so the bar is CENTRE-anchored: the fill grows left for a negative
    //    amount and right for a positive one. A left-anchored bar draws +0.5 and
    //    -0.5 as mirror images, which is the one distinction this control exists
    //    to make.
    //
    //  * The number lives *inside* the bar. A knob cell spends 11px on a caption
    //    and 12 on a readout before the dial gets anything at all
    //    (ErraSynthTheme.h:204-221), which is 67px for a control that a 34px row
    //    was giving 34 - so the readout hung into the row below. Nothing here is
    //    below the bar, so there is nothing to overlap.
    //
    //  Like ControlKnob it shows the *driven* value while the engine is moving
    //  it and the base value while a hand is on it, and it draws a tick at the
    //  base value whenever the two differ - the only way to see what a
    //  modulation will settle back to without touching the control.
    class AmountBar : public juce::Component,
                      public juce::SettableTooltipClient
    {
    public:
        //  How much of the cell is the readout rather than the rail. Public
        //  because the matrix's column header has to be centred over the rail
        //  and not over the rail plus its number, and that is a piece of
        //  geometry the header has no way to derive on its own.
        static constexpr int kReadoutWidth = 62;

        AmountBar (ErraSynthAudioProcessor& p, const std::string& name, ostheme::ThemeColour accent)
            : proc_ (p), name_ (name), accent_ (accent)
        {
            details_ = detailsFor (name);
            if (details_ != nullptr)
            {
                min_     = (double) details_->min;
                max_     = (double) details_->max;
                default_ = (double) details_->default_value;
            }
            setTooltip (details_ != nullptr ? juce::String (details_->display_name)
                                            : juce::String (name));
            syncFromEngine();
        }

        const std::string& paramName() const { return name_; }

        void syncFromEngine()
        {
            const double raw = (double) engineRawValue (proc_, name_);
            base_ = raw;

            double shown = raw;
            if (! dragging_)
                shown = (double) engineDrivenValue (proc_, name_, (float) raw);
            const bool live = std::abs (shown - raw) > 1.0e-5;

            if (std::abs (shown - value_) >= 1.0e-5 || live != live_)
            {
                value_ = shown;
                live_ = live;
                repaint();
            }
        }

        void resized() override
        {
            //  The readout takes a fixed 44px at the right-hand end and the rail
            //  takes the rest. Fixed rather than measured from the current text,
            //  because the text changes with the value ("0.250" -> "-0.9375")
            //  and a rail that changes length as the value is dragged is a rail
            //  that moves under the pointer.
            auto r = getLocalBounds().reduced (2);
            numArea_  = r.removeFromRight (kReadoutWidth);
            railArea_ = r;
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            //  The readout is a label, not the right-hand end of the rail.
            //  Without this a click on the number sets the amount to +1: the
            //  last few pixels of a slider and "past the end of the track" were the
            //  same rectangle.
            if (numArea_.contains (e.getPosition()))
                return;

            //  A click on the rail sets an amount outright, so it is an edit even
            //  without a drag: bracket it the same way, and the click plus the
            //  drag that may follow are one step.
            proc_.beginUndoGesture();
            dragging_ = true;
            // The event's own screen position beside the bar's rectangle: a
            // click that lands on a *neighbour* looks exactly like a click that
            // was aimed here and ignored, unless both numbers are on the record.
            if (moddrag::traceEnabled())
                moddrag::trace ("amountbar  down  param " + juce::String (name_)
                                + "  at " + juce::String (e.getScreenPosition().x) + " "
                                + juce::String (e.getScreenPosition().y)
                                + "  local " + juce::String (e.position.x, 1)
                                + "  screen " + getScreenBounds().toString());
            setFromX (e.position.x);
        }

        //  The rail is the only part that answers the mouse: a press on the rail
        //  sets the amount along it, so the cursor promises the horizontal
        //  gesture there and the readout keeps the plain arrow it is (a label,
        //  see mouseDown). The hover face is the same pair the flat controls
        //  use: the accent band comes up and the groove takes a thin accent rim,
        //  so "this can be taken hold of" is drawn and not only promised by the
        //  cursor.
        void updateRailHover (juce::Point<int> p, bool inside)
        {
            const bool hot = (inside && railArea_.contains (p)) || dragging_;
            if (hot == railHover_)
                return;
            railHover_ = hot;
            setMouseCursor (hot ? juce::MouseCursor::LeftRightResizeCursor
                                : juce::MouseCursor::NormalCursor);
            repaint (railArea_);
        }

        void mouseEnter (const juce::MouseEvent& e) override { updateRailHover (e.getPosition(), true); }
        void mouseMove  (const juce::MouseEvent& e) override { updateRailHover (e.getPosition(), true); }
        void mouseExit  (const juce::MouseEvent& e) override { updateRailHover (e.getPosition(), false); }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragging_)
                setFromX (e.position.x);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            //  Only a press that opened a gesture may close one: a click on the
            //  readout returns before beginUndoGesture() and must not commit a
            //  step of its own.
            const bool wasDragging = dragging_;
            dragging_ = false;
            syncFromEngine();
            updateRailHover (e.getPosition(), true);

            if (wasDragging)
                proc_.endUndoGesture();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override { apply (default_); }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            const auto rail = railArea_.toFloat();
            const float h = juce::jlimit (8.0f, 14.0f, rail.getHeight() * 0.5f);
            const auto track = juce::Rectangle<float> (rail.getX(), rail.getCentreY() - h * 0.5f,
                                                       rail.getWidth(), h);
            const float mid = track.getCentreX();

            if (neu::on())
            {
                // A groove with the fill lying in it. The fill is not raised even
                // though it is the "value" part: an amount is read as how far a
                // band has travelled along a slot, and a band floating above the
                // slot would read as two separate objects.
                //
                // Corner::Pill, not the usual `h * 0.5f` literal: the skin's
                // resolveCorner caps a corner at 0.3 of the short side, so the
                // literal used to come back as 2.4-4.2 on an 8-14px rail - a
                // squarer groove than the capsule fill drawn on top of it. Naming
                // the role is what makes the two agree.
                neu::inset (g, track, h * 0.5f, osui::kArcUnselect, 0.35f, neu::Corner::Pill);
            }
            else
            {
                g.setColour (osui::kArcUnselect);
                g.fillRoundedRectangle (track, h * 0.5f);
            }

            const float at = xFor ((float) value_);
            if (std::abs (at - mid) > 0.5f)
            {
                g.setColour (accent_.withAlpha (neu::on() ? (railHover_ ? 1.0f : 0.70f)
                                                          : (railHover_ ? 0.80f : 0.55f)));
                g.fillRoundedRectangle (juce::Rectangle<float> (juce::jmin (mid, at), track.getY(),
                                                               std::abs (at - mid), h),
                                        h * 0.5f);
            }

            if (railHover_)
            {
                g.setColour (accent_.withAlpha (0.55f));
                g.drawRoundedRectangle (track.reduced (0.5f),
                                        juce::jmax (0.0f, h * 0.5f - 0.5f), 1.0f);
            }

            // The zero line, so "no modulation" has somewhere to be read from.
            g.setColour (osui::kBodyText.withAlpha (0.55f));
            g.fillRect (mid - 0.5f, track.getY() - 1.0f, 1.0f, h + 2.0f);

            if (live_)
            {
                g.setColour (osui::kHeadingText);
                g.fillRect (xFor ((float) base_) - 0.5f, track.getY() - 2.0f, 1.0f, h + 4.0f);
            }

            // Reserve one extra figure for fine amounts. The decimal point
            // stays put when the sign changes or a fourth digit appears.
            const auto font = osui::valueFont (13.0f);
            auto box = numArea_.withTrimmedRight (2);
            const auto text = amountText (value_);
            if (text.fromFirstOccurrenceOf (".", false, false).length() == 3)
                box.removeFromRight (juce::roundToInt (osui::tabularDigitWidth (font)));
            g.setColour (osui::kHeadingText);
            osui::drawTabular (g, text, box, font, juce::Justification::centredRight);
        }

        static juce::String amountText (double v)
        {
            if (! std::isfinite (v)) return "-";
            if (std::abs (v) < 0.00005) return "0.000";
            return (v > 0.0 ? "+" : "-") + juce::String (std::abs (v), std::abs (v) < 0.01 ? 4 : 3);
        }

    private:
        float xFor (float v) const
        {
            const auto rail = railArea_.toFloat();
            if (max_ - min_ < 1.0e-9)
                return rail.getCentreX();

            const double t = ((double) v - min_) / (max_ - min_);
            return rail.getX() + (float) juce::jlimit (0.0, 1.0, t) * rail.getWidth();
        }

        void setFromX (float px)
        {
            const auto rail = railArea_.toFloat();
            const double t = juce::jlimit (0.0, 1.0,
                                           ((double) px - (double) rail.getX())
                                               / (double) juce::jmax (1.0f, rail.getWidth()));
            apply (min_ + t * (max_ - min_));
        }

        void apply (double v)
        {
            value_ = juce::jlimit (min_, max_, v);
            live_ = false;
            proc_.setControlValue (name_, (vital::mono_float) value_);
            repaint();
        }

        ErraSynthAudioProcessor& proc_;
        std::string name_;
        ostheme::ThemeColour accent_;
        const vital::ValueDetails* details_ = nullptr;
        double min_ = -1.0, max_ = 1.0, default_ = 0.0;
        double value_ = 0.0, base_ = 0.0;
        bool live_ = false, dragging_ = false;
        // True while the pointer is on the rail (not the readout). See
        // updateRailHover: it drives both the horizontal cursor and the hover
        // face on the track.
        bool railHover_ = false;
        //  Written by resized(), read by paint() and by both mouse handlers, so
        //  the picture and the hit test cannot disagree about where the rail
        //  ends and the readout begins.
        juce::Rectangle<int> railArea_, numArea_;
    };

    // ---- a cell whose text you can click to change --------------------------
    //
    // Named MenuCell, not ChoiceCell: `osui::ChoiceCell` is already taken by the
    // parameter dropdown cell in ControlCells.h, and the two are different
    // things - that one wraps a juce::ComboBox bound to one parameter, this one
    // is a caption whose list comes from somewhere else entirely.
    //
    // The matrix's SOURCE and DESTINATION are the two names that say what a row
    // connects, and they were the only two things in the row that could not be
    // changed from the row: both were plain juce::Labels, and the only way to
    // build a connection was to drag one in from the dock. Vital gives both to a
    // ModulationSelector - a slider whose mouseDown opens a popup
    // (modulation_matrix.cpp:307-317) - and this is that idea with the table's
    // own typography kept.
    //
    // A juce::Label does the painting, as a child. That is the whole "make it
    // editable without making it look edited" requirement: idle, this cell is
    // the label it replaced, because it *is* a label. The font, the 1px inset
    // and the squeeze-to-fit are not re-derived here, so none of them can be
    // subtly wrong. What this component adds is the hover state - the accented
    // text and a quiet well behind it - and the click.
    class MenuCell : public juce::Component,
                     public juce::SettableTooltipClient,
                     public ostheme::SkinAware
    {
    public:
        MenuCell()
        {
            // The child must not eat the click or the tooltip: this component is
            // the target, and the label is only how it paints.
            label_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (label_);
        }

        void setText (const juce::String& text)
        {
            label_.setText (text, juce::dontSendNotification);
        }

        // The same two properties the plain label was given: the font, and how
        // far the text may be squeezed before it is ellipsised.
        void setFont (const juce::Font& font) { label_.setFont (font); }
        void setMinimumHorizontalScale (float s) { label_.setMinimumHorizontalScale (s); }
        void setJustificationType (juce::Justification j) { label_.setJustificationType (j); }

        // A plain colour rather than a Label ColourId, because the caller is the
        // one that knows which state it is drawing: the matrix dims the source
        // of an empty row and lights the destination of a used one.
        //
        // Kept as a slot *and* an alpha rather than as one resolved colour, and
        // that pair is the reason this component is SkinAware: idle and accent
        // are combined in setColours() below, so either half left resolved would
        // pin the cell to the skin it was built with. A single stored colour
        // could have been written down as one `skinColour` property; a decision
        // between two of them cannot, so it gets recomputed instead.
        void setTextColour (ostheme::ThemeColour c, float alpha = -1.0f)
        {
            idle_ = c;
            idleAlpha_ = alpha;
            setColours();
        }

        // A handle rather than a colour: this cell paints its own hover tint and
        // tells its label which colour to be, and both of those come from here.
        // A resolved copy would be the table as of the cell's construction, and
        // the modulation matrix is rebuilt far less often than the skin changes.
        void setAccent (ostheme::ThemeColour c)
        {
            accent_ = c;
            setColours();
        }

        // Clickable only when there is something to choose. A cell that opens a
        // menu with nothing useful in it is worse than a cell that opens none.
        void setChoosable (bool on)
        {
            if (choosable_ == on)
                return;
            choosable_ = on;
            setColours();
            setMouseCursor (on ? juce::MouseCursor::PointingHandCursor
                               : juce::MouseCursor::NormalCursor);
            repaint();
        }

        bool isChoosable() const { return choosable_; }

        void onClick (std::function<void()> fn) { onClick_ = std::move (fn); }

        juce::Label& label() { return label_; }

        void resized() override { label_.setBounds (getLocalBounds()); }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            if (! hot_ || ! choosable_)
                return;

            // Behind the text, and deliberately quiet: the row already carries a
            // table's worth of rules, and this is a hover, not a state. In neu
            // the outline goes - a 1px ring is a border, and a border is the one
            // thing this skin never draws - so the tint alone carries the hover,
            // which is also why it goes a little further than it used to.
            const auto r = getLocalBounds().toFloat();
            g.setColour (accent_.withAlpha (neu::on() ? 0.17f : 0.13f));
            g.fillRoundedRectangle (r, neu::corner (3.0f, juce::jmin (r.getWidth(), r.getHeight())));

            if (! neu::on())
            {
                g.setColour (accent_.withAlpha (0.40f));
                g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { setHot (true); }
        void mouseExit  (const juce::MouseEvent&) override { setHot (false); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            // Same reason as AmountBar's: the only way to tell a click that
            // missed from one that arrived on a neighbour is to record where the
            // event says it was, next to where this cell says it is.
            if (moddrag::traceEnabled())
                moddrag::trace ("menucell  down  at "
                                + juce::String (e.getScreenPosition().x) + " "
                                + juce::String (e.getScreenPosition().y)
                                + "  choosable " + juce::String (choosable_ ? 1 : 0)
                                + "  screen " + getScreenBounds().toString());

            if (choosable_ && onClick_)
                onClick_();
        }

    private:
        void setHot (bool on)
        {
            if (hot_ == on)
                return;
            hot_ = on;
            setColours();
            repaint();
        }

        void setColours()
        {
            const juce::Colour idle = idleAlpha_ >= 0.0f
                                        ? ((juce::Colour) idle_).withAlpha (idleAlpha_)
                                        : (juce::Colour) idle_;
            label_.setColour (juce::Label::textColourId,
                              (hot_ && choosable_) ? (juce::Colour) accent_ : idle);
        }

        // See setTextColour: the "which of the two" decision lives in setColours,
        // so a skin change re-runs it rather than trying to store its result.
        void refreshSkinColours() override { setColours(); }

        juce::Label label_;
        std::function<void()> onClick_;
        ostheme::ThemeColour idle_ = osui::kBodyText;
        float idleAlpha_ = -1.0f;
        ostheme::ThemeColour accent_ = osui::kAccentMatrix.base;
        bool hot_ = false;
        bool choosable_ = false;
    };
}
