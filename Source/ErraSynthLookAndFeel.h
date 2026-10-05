#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

// ============================================================================
//  ErraSynth panel styling.
//
//  The palette is copied verbatim from Vital's stock skin
//  (vital-src/default.vitalskin) so the plugin sits next to Vital without
//  clashing; the per-module accents are that file's "Widget Primary 1" values
//  for Oscillator / Envelope / Filter / Flanger / Delay / Reverb.
//
//  Only appearance lives here - no parameter, attachment or engine code.
// ============================================================================
namespace oslaf
{
    // ---- default.vitalskin, verbatim ----
    inline const juce::Colour kBackground   { 0xff262a2d };  // "Background"
    inline const juce::Colour kWidgetBg     { 0xff1d2125 };  // "Widget Background"
    inline const juce::Colour kHeadingBg    { 0xff3e4245 };  // "Body Heading Background"
    inline const juce::Colour kBody         { 0xff4c4f52 };  // "Body"
    inline const juce::Colour kBodyText     { 0xffd3d6d6 };  // "Body Text"
    inline const juce::Colour kHeadingText  { 0xffdfdfdf };  // "Heading Text"
    inline const juce::Colour kBorder       { 0x8fffffff };  // "Border" (8ffffff)
    inline const juce::Colour kTextBg       { 0xff2c3033 };  // "Text Component Background"
    inline const juce::Colour kRotaryBody   { 0xff262a2e };  // "Rotary Body"
    inline const juce::Colour kRotaryBorder { 0xff4c4f52 };  // "Rotary Body Border"
    inline const juce::Colour kHand         { 0xffffffff };  // "Rotary Hand"
    inline const juce::Colour kArcUnselect  { 0xff4c4f52 };  // "Rotary Arc Unselected"

    // ---- module accents ("Widget Primary 1" per section) ----
    inline const juce::Colour kOsc     { 0xff1de9b6 };  // Oscillator
    inline const juce::Colour kEnv     { 0xff64ffda };  // Envelope
    inline const juce::Colour kFilter  { 0xffffb74d };  // Filter
    inline const juce::Colour kFlanger { 0xffffd740 };  // Flanger
    inline const juce::Colour kDelay   { 0xffff99e9 };  // Delay
    inline const juce::Colour kReverb  { 0xff8fa0ff };  // Reverb
    inline const juce::Colour kMaster  { 0xffaa88ff };  // UI Action Button

    // ---- matching "Widget Primary 2": the far stop of each module gradient ----
    inline const juce::Colour kOsc2     { 0xff40c4ff };
    inline const juce::Colour kEnv2     { 0xff40c4ff };
    inline const juce::Colour kFilter2  { 0xffff8180 };
    inline const juce::Colour kFlanger2 { 0xffffc900 };
    inline const juce::Colour kDelay2   { 0xffff99e9 };
    inline const juce::Colour kReverb2  { 0xff8fa0ff };
    inline const juce::Colour kMaster2  { 0xff8464d2 };
}

class ErraSynthLookAndFeel : public juce::LookAndFeel_V4
{
public:
    ErraSynthLookAndFeel()
    {
        setColour (juce::Slider::textBoxBackgroundColourId,  oslaf::kTextBg);
        setColour (juce::Slider::textBoxOutlineColourId,     juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxTextColourId,        oslaf::kHeadingText);
        setColour (juce::Slider::textBoxHighlightColourId,   oslaf::kOsc.withAlpha (0.35f));

        setColour (juce::ComboBox::backgroundColourId,       oslaf::kTextBg);
        setColour (juce::ComboBox::outlineColourId,          oslaf::kBody.withAlpha (0.75f));
        setColour (juce::ComboBox::textColourId,             oslaf::kBodyText);
        setColour (juce::ComboBox::arrowColourId,            oslaf::kBodyText);

        setColour (juce::PopupMenu::backgroundColourId,      oslaf::kWidgetBg);
        setColour (juce::PopupMenu::textColourId,            oslaf::kBodyText);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, oslaf::kOsc.withAlpha (0.28f));
        setColour (juce::PopupMenu::highlightedTextColourId, oslaf::kHeadingText);

        setColour (juce::TextButton::textColourOffId,        oslaf::kHeadingText);
        setColour (juce::TextButton::textColourOnId,         oslaf::kHeadingText);

        setColour (juce::TooltipWindow::backgroundColourId,  oslaf::kWidgetBg);
        setColour (juce::TooltipWindow::textColourId,        oslaf::kBodyText);
        setColour (juce::TooltipWindow::outlineColourId,     oslaf::kBody.withAlpha (0.9f));
    }

    // ------------------------------------------------------------------
    //  Rotary knob, Vital layout: a thin value arc wrapped around a filled
    //  body, with a straight white hand pointing at the current value.
    // ------------------------------------------------------------------
    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                           float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                           juce::Slider& slider) override
    {
        const juce::Colour accent  = slider.findColour (juce::Slider::rotarySliderFillColourId);
        const juce::Colour accent2 = slider.findColour (juce::Slider::thumbColourId);
        const juce::Rectangle<float> area ((float) x, (float) y, (float) width, (float) height);

        // Clamp the drawn size so every knob renders the same diameter no matter
        // how wide its layout cell happens to be.
        const float size = juce::jmin (juce::jmin (area.getWidth(), area.getHeight()), 94.0f);
        if (size < 14.0f)
            return;

        const float centreX = area.getCentreX();
        const float centreY = area.getCentreY();
        const float thickness = juce::jmax (2.0f, size * 0.052f);
        const float arcRadius = size * 0.5f - thickness * 0.5f;
        const float angle = rotaryStartAngle
                          + juce::jlimit (0.0f, 1.0f, sliderPos) * (rotaryEndAngle - rotaryStartAngle);
        const bool live = slider.isMouseOverOrDragging (true) || slider.isMouseButtonDown();

        auto stroke = [&g] (const juce::Path& p, juce::Colour c, float w)
        {
            g.setColour (c);
            g.strokePath (p, juce::PathStrokeType (w, juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));
        };

        // 1. full-sweep track
        {
            juce::Path p;
            p.addCentredArc (centreX, centreY, arcRadius, arcRadius, 0.0f,
                             rotaryStartAngle, rotaryEndAngle, true);
            stroke (p, oslaf::kArcUnselect, thickness);
        }

        // 2. travelled arc, plus a soft halo while the knob is live.  The arc runs
        //    through a vertical two-stop gradient, the way Vital's "Widget Primary
        //    1 -> 2" pairs do.
        if (std::abs (angle - rotaryStartAngle) > 0.004f)
        {
            juce::Path p;
            p.addCentredArc (centreX, centreY, arcRadius, arcRadius, 0.0f,
                             rotaryStartAngle, angle, true);
            if (live)
                stroke (p, accent.withAlpha (0.20f), thickness * 2.6f);

            juce::ColourGradient grad (accent,  centreX, centreY - arcRadius,
                                       accent2, centreX, centreY + arcRadius, false);
            g.setGradientFill (grad);
            g.strokePath (p, juce::PathStrokeType (thickness, juce::PathStrokeType::curved,
                                                              juce::PathStrokeType::rounded));
        }

        // 3. body
        const float bodyRadius = arcRadius - thickness * 0.5f - juce::jmax (1.5f, size * 0.02f);
        if (bodyRadius > 4.0f)
        {
            juce::ColourGradient body (oslaf::kRotaryBody.brighter (live ? 0.26f : 0.10f),
                                       centreX, centreY - bodyRadius,
                                       oslaf::kRotaryBody.darker (0.42f),
                                       centreX, centreY + bodyRadius, false);
            g.setGradientFill (body);
            g.fillEllipse (centreX - bodyRadius, centreY - bodyRadius,
                           bodyRadius * 2.0f, bodyRadius * 2.0f);
            g.setColour (oslaf::kRotaryBorder.withAlpha (live ? 1.0f : 0.7f));
            g.drawEllipse (centreX - bodyRadius, centreY - bodyRadius,
                           bodyRadius * 2.0f, bodyRadius * 2.0f, 1.1f);
        }

        // 4. hand (0 rad points up, positive turns clockwise - same convention
        //    as the angles JUCE hands us)
        //
        //    It stops short of the rim on purpose. The ring between the tip and
        //    the border is where a modulation connection draws its band, and it
        //    has to be a stretch of body that the hand does not claim: a dial
        //    with a band on it otherwise turns its own pointer into one more arc
        //    to tell apart. Shortening the hand costs nothing - what it points at
        //    is still unambiguous at 0.68 of the radius - and buys the bands a
        //    collar of their own. See osui::moddrag::paintModulationRing.
        {
            const float inner = bodyRadius * 0.22f;
            const float outer = bodyRadius * 0.68f;
            juce::Path hand;
            hand.startNewSubPath (centreX + inner * std::sin (angle), centreY - inner * std::cos (angle));
            hand.lineTo          (centreX + outer * std::sin (angle), centreY - outer * std::cos (angle));
            g.setColour (oslaf::kHand.withAlpha (live ? 1.0f : 0.86f));
            g.strokePath (hand, juce::PathStrokeType (juce::jmax (1.6f, size * 0.050f),
                                                      juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));
        }
    }

    // ------------------------------------------------------------------
    juce::Label* createSliderTextBox (juce::Slider& slider) override
    {
        auto* label = juce::LookAndFeel_V4::createSliderTextBox (slider);
        label->setFont (juce::FontOptions (10.5f, juce::Font::bold));
        // Squeeze the text rather than letting it turn into an ellipsis; the
        // readout is the only place the exact value is visible.
        label->setMinimumHorizontalScale (0.62f);
        return label;
    }

    // A dropdown sits in the same narrow cell as a knob readout, and a
    // parameter's values are words ("Unison", "Positive", "Analog"), so the
    // default size clips them. Smaller face, and allow it to compress.
    //
    // The face is set again in positionComboBoxText below, which runs on every
    // resize and is the one that actually wins - keep the two in step.
    juce::Label* createComboBoxTextBox (juce::ComboBox& box) override
    {
        auto* label = juce::LookAndFeel_V4::createComboBoxTextBox (box);
        label->setFont (juce::FontOptions (10.0f));
        label->setMinimumHorizontalScale (0.62f);
        return label;
    }

    // The stock V4 body fights both of the things above: it reserves a flat 30px
    // for the arrow (drawComboBox draws ours in the right ~15px), and it calls
    // getComboBoxFont(), whose jmin(16, height * 0.85) throws away the 10px face
    // createComboBoxTextBox just asked for. A dock cell is ~57px wide, so the
    // text area came out 23px under a 16px face and every value that was not a
    // single letter was ellipsised - "Tempo" showed as "T...".
    //
    // Cells that really are wide (a page, the AI panel) keep the stock layout, so
    // nothing already readable changes size; only the narrow ones take the
    // compact rule.
    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        if (box.getWidth() >= 100)
        {
            juce::LookAndFeel_V4::positionComboBoxText (box, label);
            return;
        }

        constexpr int kArrowW = 17;      // our arrow lives in the right ~15px
        label.setBounds (3, 1,
                         juce::jmax (14, box.getWidth() - 3 - kArrowW),
                         box.getHeight() - 2);
        label.setFont (juce::FontOptions (10.0f));
    }

    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override
    {
        return juce::FontOptions (juce::jmin (12.5f, (float) buttonHeight * 0.52f), juce::Font::bold);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& button,
                               const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override
    {
        auto base = backgroundColour;
        if (button.isEnabled())
        {
            if (shouldDrawButtonAsDown)             base = base.brighter (0.22f);
            else if (shouldDrawButtonAsHighlighted) base = base.brighter (0.11f);
        }
        else
        {
            base = base.withMultipliedAlpha (0.5f);
        }

        const auto r = button.getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (base);
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (base.brighter (0.55f).withAlpha (0.45f));
        g.drawRoundedRectangle (r, 5.0f, 1.0f);
    }

    // ------------------------------------------------------------------
    //  The main tab bar. The stock V4 drawing is a row of fat rounded
    //  buttons that reads nothing like the custom-drawn strip every page
    //  uses under it, so the two levels of tabs disagree about what a tab
    //  looks like. This mirrors osui::SubTabStrip instead: flat widget
    //  background on the selected tab, an accent bar along its bottom
    //  edge, quiet text everywhere else.
    void drawTabButton (juce::TabBarButton& button, juce::Graphics& g,
                        bool isMouseOver, bool isMouseDown) override
    {
        auto r = button.getLocalBounds().toFloat().reduced (0.5f);
        const bool selected = button.getToggleState();

        if (selected)
        {
            g.setColour (oslaf::kWidgetBg);
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (oslaf::kOsc);
            g.fillRoundedRectangle (r.removeFromBottom (2.5f), 1.0f);
        }
        else if (isMouseOver || isMouseDown)
        {
            g.setColour (oslaf::kWidgetBg.withAlpha (0.5f));
            g.fillRoundedRectangle (r, 4.0f);
        }

        g.setColour (selected ? oslaf::kHeadingText
                              : oslaf::kBodyText.withAlpha (isMouseOver ? 0.95f : 0.62f));
        g.setFont (getTabButtonFont (button, (float) button.getHeight()));
        g.drawText (button.getButtonText().toUpperCase(),
                    r.reduced (6, 0).toNearestInt(), juce::Justification::centred);
    }

    juce::Font getTabButtonFont (juce::TabBarButton&, float height) override
    {
        return juce::FontOptions (juce::jmin (11.5f, height * 0.52f), juce::Font::bold);
    }

    int getTabButtonBestWidth (juce::TabBarButton&, int tabDepth) override
    {
        return juce::jmax (64, tabDepth * 3);   // the stock padding is chunkier
    }

    void drawComboBox (juce::Graphics& g, int width, int height, bool,
                       int, int, int, int, juce::ComboBox& box) override
    {
        const auto r = juce::Rectangle<float> (0.5f, 0.5f, (float) width - 1.0f, (float) height - 1.0f);
        g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (box.findColour (juce::ComboBox::outlineColourId));
        g.drawRoundedRectangle (r, 5.0f, 1.0f);

        const float cx = (float) width - 11.0f;
        const float cy = (float) height * 0.5f;
        juce::Path arrow;
        arrow.addTriangle (cx - 4.0f, cy - 2.2f, cx + 4.0f, cy - 2.2f, cx, cy + 2.6f);
        g.setColour (box.findColour (juce::ComboBox::arrowColourId)
                        .withAlpha (box.isEnabled() ? 0.9f : 0.35f));
        g.fillPath (arrow);
    }

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ErraSynthLookAndFeel)
};
