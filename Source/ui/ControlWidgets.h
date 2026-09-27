#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <string>
#include "PluginProcessor.h"
#include "ErraSynthTheme.h"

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

    // ---- knob ---------------------------------------------------------------

    class ControlKnob : public juce::Slider
    {
    public:
        ControlKnob (ErraSynthAudioProcessor& p, const std::string& name, juce::Colour accent, juce::Colour accentTip)
            : proc_ (p), name_ (name)
        {
            details_ = detailsFor (name);
            accent_ = accent;

            setSliderStyle (juce::Slider::RotaryVerticalDrag);
            setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, osui::metrics::kKnobValue);
            setDoubleClickReturnValue (true, details_ ? details_->default_value : 0.0);
            setColour (juce::Slider::rotarySliderFillColourId, accent);
            setColour (juce::Slider::thumbColourId, accentTip);
            setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            setColour (juce::Slider::textBoxTextColourId, osui::kHeadingText);
            setColour (juce::Slider::textBoxHighlightColourId, accent.withAlpha (0.35f));
            setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);

            if (details_ != nullptr)
                setRange ((double) details_->min, (double) details_->max, 0.0);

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
            updateText();
        }

        const std::string& paramName() const { return name_; }

        void syncFromEngine()
        {
            const float raw = engineRawValue (proc_, name_);
            baseValue_ = raw;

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
            if (! isMouseButtonDown())
                shown = engineDrivenValue (proc_, name_, raw);
            const bool live = std::abs (shown - raw) > 1.0e-5f;

            if (std::abs ((double) shown - getValue()) >= 1.0e-5 || live != live_)
            {
                syncing_ = true;
                setValue ((double) shown, juce::dontSendNotification);
                syncing_ = false;
                // the readout has to follow even when the value rounds to the same text
                updateText();
                repaint();
            }
            live_ = live;
        }

        // The un-modulated value the engine holds - where the dial settles when
        // the modulators let go, and what a modulation band is measured against.
        float baseValue() const { return baseValue_; }
        bool modulated() const { return live_; }

        juce::Colour accent() const { return accent_; }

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
            setTextBoxStyle (on ? juce::Slider::NoTextBox : juce::Slider::TextBoxBelow,
                             false, on ? 0 : 62, on ? 0 : osui::metrics::kKnobValue);
            updateText();
        }

        bool isCompact() const { return compact_; }

    private:
        juce::String displayText (double raw) const
        {
            if (details_ == nullptr)
                return formatNumber (raw);

            const juce::String units = shortenUnits (juce::String (details_->display_units));
            auto shown = toDisplayed (raw, *details_);

            // A "%" unit means the engine stores 0..1 and the user thinks 0..100.
            // One decimal place for all of them, so a row of readouts does not
            // mix "50.00%" with "0%".
            if (units == "%")
                return juce::String (shown, 1) + "%";

            juce::String text = formatNumber (shown);
            if (units.isEmpty())
                return text;
            return text + " " + units;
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

        ErraSynthAudioProcessor& proc_;
        std::string name_;
        const vital::ValueDetails* details_ = nullptr;
        juce::Colour accent_;
        bool syncing_ = false;
        bool compact_ = false;
        float baseValue_ = 0.0f;     // the engine's own value, modulation excluded
        bool live_ = false;          // a modulator is currently moving the readout
    };

    // ---- dropdown -----------------------------------------------------------

    class ControlChoice : public juce::ComboBox
    {
    public:
        ControlChoice (ErraSynthAudioProcessor& p, const std::string& name, juce::Colour accent)
            : proc_ (p), name_ (name), accent_ (accent)
        {
            details_ = detailsFor (name);

            const int count = details_ ? labelCount (*details_) : 0;
            for (int i = 0; i < count; ++i)
            {
                const juce::String label = (details_->string_lookup != nullptr)
                                         ? juce::String (details_->string_lookup[i])
                                         : juce::String (i);
                addItem (label, i + 1);          // ComboBox ids are 1-based
            }

            setColour (juce::ComboBox::backgroundColourId, osui::kTextBg);
            setColour (juce::ComboBox::outlineColourId, accent.withAlpha (0.55f));
            setColour (juce::ComboBox::textColourId, osui::kBodyText);
            setColour (juce::ComboBox::arrowColourId, accent);

            onChange = [this]
            {
                if (syncing_ || details_ == nullptr)
                    return;
                const int index = getSelectedId() - 1;
                if (index < 0)
                    return;
                proc_.setControlValue (name_, (vital::mono_float) (details_->min + index));
            };

            if (details_ != nullptr)
                accent_ = accent;

            syncFromEngine();
        }

        const std::string& paramName() const { return name_; }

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
            const juce::String label = (details_->string_lookup != nullptr)
                                     ? juce::String (details_->string_lookup[index])
                                     : juce::String (index);
            const juce::String full = juce::String (details_->display_name) + ":  " + label;
            if (getTooltip() != full)
                setTooltip (full);

            if (getSelectedId() == index + 1)
                return;

            syncing_ = true;
            setSelectedId (index + 1, juce::dontSendNotification);
            syncing_ = false;
        }

        juce::Colour accent() const { return accent_; }

    private:
        ErraSynthAudioProcessor& proc_;
        std::string name_;
        const vital::ValueDetails* details_ = nullptr;
        juce::Colour accent_;
        bool syncing_ = false;
    };

    // ---- switch -------------------------------------------------------------

    class ControlSwitch : public juce::Button
    {
    public:
        ControlSwitch (ErraSynthAudioProcessor& p, const std::string& name, juce::Colour accent)
            : juce::Button (name), proc_ (p), name_ (name), accent_ (accent)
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

        // A small rounded pill: dim when off, module-coloured when on. This is
        // the LED that Vital draws next to a module title.
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const bool on = getToggleState();
            auto r = getLocalBounds().toFloat().reduced (1.0f);

            const float radius = juce::jmin (r.getHeight(), r.getWidth()) * 0.5f;
            juce::Rectangle<float> pill (r.getCentreX() - radius, r.getCentreY() - radius,
                                         radius * 2.0f, radius * 2.0f);

            juce::Colour fill = on ? accent_ : osui::kArcUnselect;
            if (over || down)
                fill = fill.brighter (0.25f);

            g.setColour (fill.withAlpha (on ? 1.0f : 0.75f));
            g.fillEllipse (pill);

            g.setColour (on ? accent_.brighter (0.6f) : osui::kBody);
            g.drawEllipse (pill, 1.2f);

            if (on)
            {
                g.setColour (accent_.withAlpha (0.35f));
                g.drawEllipse (pill.expanded (2.5f), 2.0f);
            }
        }

        juce::Colour accent() const { return accent_; }

    private:
        ErraSynthAudioProcessor& proc_;
        std::string name_;
        const vital::ValueDetails* details_ = nullptr;
        juce::Colour accent_;
        bool syncing_ = false;
    };
}
