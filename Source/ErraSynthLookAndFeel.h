#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include "ui/Theme.h"
#include "ui/NeuStyle.h"
#include "ui/UiFont.h"

// ============================================================================
//  ErraSynth panel styling.
//
//  The palette is copied verbatim from Vital's stock skin
//  (vital-src/default.vitalskin) so the plugin sits next to Vital without
//  clashing; the per-module accents are that file's "Widget Primary 1" values
//  for Oscillator / Envelope / Filter / Flanger / Delay / Reverb.
//
//  The values are now *defaults in the skin table* rather than compile-time
//  constants: `kBodyText` is a 4-byte slot handle that happens to resolve to
//  vital's #d3d6d6 until a skin says otherwise. Nothing about the default look
//  changed - see Source/ui/Theme.h.
//
//  Only appearance lives here - no parameter, attachment or engine code.
// ============================================================================
namespace oslaf
{
    // ---- default.vitalskin, verbatim ----
    inline const ostheme::ThemeColour kBackground   { ostheme::ColorId::background   };  // "Background"
    inline const ostheme::ThemeColour kWidgetBg     { ostheme::ColorId::widgetBg     };  // "Widget Background"
    inline const ostheme::ThemeColour kHeadingBg    { ostheme::ColorId::headingBg    };  // "Body Heading Background"
    inline const ostheme::ThemeColour kBody         { ostheme::ColorId::body         };  // "Body"
    inline const ostheme::ThemeColour kBodyText     { ostheme::ColorId::bodyText     };  // "Body Text"
    inline const ostheme::ThemeColour kHeadingText  { ostheme::ColorId::headingText  };  // "Heading Text"
    inline const ostheme::ThemeColour kBorder       { ostheme::ColorId::border       };  // "Border" (8ffffff)
    inline const ostheme::ThemeColour kTextBg       { ostheme::ColorId::textBg       };  // "Text Component Background"
    inline const ostheme::ThemeColour kRotaryBody   { ostheme::ColorId::rotaryBody   };  // "Rotary Body"
    inline const ostheme::ThemeColour kRotaryBorder { ostheme::ColorId::rotaryBorder };  // "Rotary Body Border"
    inline const ostheme::ThemeColour kHand         { ostheme::ColorId::hand         };  // "Rotary Hand"
    inline const ostheme::ThemeColour kArcUnselect  { ostheme::ColorId::arcUnselect  };  // "Rotary Arc Unselected"

    // The page behind the module panels. It is an *editor* slot rather than one
    // of vital's, and the mirror is spelled here because this header cannot
    // include ui/ErraSynthTheme.h - that one includes this one. Same handle,
    // same slot: the value cannot drift, only the spelling.
    inline const ostheme::ThemeColour kPageBg       { ostheme::ColorId::pageBg       };

    // ---- module accents ("Widget Primary 1" per section) ----
    inline const ostheme::ThemeColour kOsc     { ostheme::ColorId::accentOsc    };  // Oscillator
    inline const ostheme::ThemeColour kEnv     { ostheme::ColorId::accentEnv    };  // Envelope
    inline const ostheme::ThemeColour kFilter  { ostheme::ColorId::accentFilter };  // Filter
    inline const ostheme::ThemeColour kFlanger { ostheme::ColorId::accentFx     };  // Flanger
    inline const ostheme::ThemeColour kDelay   { ostheme::ColorId::accentDelay  };  // Delay
    inline const ostheme::ThemeColour kReverb  { ostheme::ColorId::accentReverb };  // Reverb
    inline const ostheme::ThemeColour kMaster  { ostheme::ColorId::accentVoice  };  // UI Action Button

    // ---- matching "Widget Primary 2": the far stop of each module gradient ----
    inline const ostheme::ThemeColour kOsc2     { ostheme::ColorId::accentOsc2    };
    inline const ostheme::ThemeColour kEnv2     { ostheme::ColorId::accentEnv2    };
    inline const ostheme::ThemeColour kFilter2  { ostheme::ColorId::accentFilter2 };
    inline const ostheme::ThemeColour kFlanger2 { ostheme::ColorId::accentFx2     };
    inline const ostheme::ThemeColour kDelay2   { ostheme::ColorId::accentDelay2  };
    inline const ostheme::ThemeColour kReverb2  { ostheme::ColorId::accentReverb2 };
    inline const ostheme::ThemeColour kMaster2  { ostheme::ColorId::accentVoice2  };
}

class ErraSynthLookAndFeel : public juce::LookAndFeel_V4
{
public:
    //  The tab strip's two numbers. kTabLabelHeight is the height a tab label is
    //  measured at - see getTabButtonBestWidth, which measures before the bar
    //  has laid anything out. kTabMaxWidth is the widest a single cell may grow
    //  when there are only a few tabs to share the bar.
    static constexpr float kTabLabelHeight = 11.5f;
    static constexpr int   kTabMaxWidth    = 140;

    ErraSynthLookAndFeel()
    {
        refresh();
    }

    // (Re)apply every colour this LookAndFeel owns, from the skin table.
    //
    // Called from the constructor and again by the editor once a skin has been
    // read, because the constructor runs during member initialisation - before
    // the editor's own body, which is where the skin is loaded. One method means
    // the two calls cannot end up listing different colours.
    void refresh()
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

        // ---- the containers -------------------------------------------------
        //  Everything above is a widget with a slot of its own. These are
        //  containers, and `refresh()` simply never named them, so they kept
        //  LookAndFeel_V4's own scheme and were the one part of the window that
        //  no skin could reach - at launch or after a change, equally.
        //
        //  `backgroundColourId` is what a TabbedComponent fills *behind* the tab
        //  bar and around the content box. It is **not** the page: the content
        //  area is filled a second time, on top, out of the colour stored per
        //  tab (juce_TabbedComponent.cpp:256), which is where the page
        //  background actually comes from and where the live-update fix for it
        //  lives (ErraSynthEditor::applySkinChange). Getting these two confused
        //  costs a build cycle: setting this one alone moved the total on a
        //  NeuLight -> stock switch from 33 527 px to 29 652 px and stopped,
        //  because the remaining gutters were being painted by the other fill.
        setColour (juce::TabbedComponent::backgroundColourId, oslaf::kPageBg);
        setColour (juce::TabbedComponent::outlineColourId,    juce::Colours::transparentBlack);

        // Same omission, same class of failure: a ScrollBar is drawn entirely by
        // the scheme, so under a skin that has a scrollbar on screen it was
        // wearing the other one. Both of these are read through findColour, so
        // setting them here is enough for the next paint to use them.
        setColour (juce::ScrollBar::backgroundColourId,      juce::Colours::transparentBlack);
        setColour (juce::ScrollBar::thumbColourId,           oslaf::kBody.withAlpha (0.55f));

        // The window's own backdrop: what the standalone fills around the editor
        // and what any juce::DocumentWindow fills before its content exists.
        setColour (juce::ResizableWindow::backgroundColourId, oslaf::kBackground);

        // A raised button on a light card has to *be* the card's colour, or the
        // lighting reads as a dark brick lying on a surface rather than as the
        // surface rising. Only neu takes this over: flat has always used V4's
        // own button scheme, and changing that would move the stock look.
        //
        // Written as a choice and not as `if (neu) { setColour (...) }`, which
        // is what it was. A gate that only writes on the way in never writes on
        // the way out, so every TextButton kept the last skin's surface after a
        // switch away from neu - visibly a light pill on a dark page, and the
        // only one of these that could not heal itself: the text colours and the
        // ComboBox outline above are re-set unconditionally first, so leaving
        // neu restores them, while `buttonColourId` had no flat-side value at
        // all. Measured on NeuLight -> stock: 21 828 px on MODULES and 18 832 on
        // PRESETS, all of it LOAD .WASM / REFRESH.
        //
        // The flat side reads the colour scheme rather than repeating a number,
        // because V4's constructor is where these come from in the first place
        // (juce_LookAndFeel_V4.cpp:1345) - a literal here would be a second copy
        // of a table that already exists, and the first one to drift.
        setColour (juce::TextButton::buttonColourId,
                   ostheme::style().neu
                       ? juce::Colour (oslaf::kWidgetBg)
                       : getCurrentColourScheme().getUIColour (ColourScheme::widgetBackground));

        if (ostheme::style().neu)
        {
            setColour (juce::TextButton::textColourOffId,    oslaf::kBodyText);
            setColour (juce::TextButton::textColourOnId,     oslaf::kBodyText);
            setColour (juce::ComboBox::outlineColourId,      juce::Colours::transparentBlack);
        }
    }

    //  Where the pointer sits on a control that takes no cursor of its own:
    //  a button or a dropdown is clickable, so the hand says so. Components
    //  that already named a cursor keep it - a drag bar's axis arrows, an
    //  I-beam readout - and disabled controls stay on the plain arrow.
    //
    //  Asked here rather than at every call site because there are a hundred
    //  plain TextButtons and ComboBoxes: the stock arrow was on all of them
    //  while the custom-drawn buttons beside them raised a hand, which is the
    //  same "some answer, some do not" split UX-003 is unifying.
    juce::MouseCursor getMouseCursorFor (juce::Component& component) override
    {
        if (component.getMouseCursor() == juce::MouseCursor::ParentCursor)
        {
            for (auto* c = &component; c != nullptr; c = c->getParentComponent())
            {
                const auto cur = c->getMouseCursor();
                if (cur != juce::MouseCursor::ParentCursor)
                    return cur;

                if (auto* b = dynamic_cast<juce::Button*> (c))
                    return b->isEnabled() ? juce::MouseCursor::PointingHandCursor
                                          : juce::MouseCursor::NormalCursor;

                if (auto* box = dynamic_cast<juce::ComboBox*> (c))
                    return box->isEnabled() ? juce::MouseCursor::PointingHandCursor
                                            : juce::MouseCursor::NormalCursor;
            }
        }

        return juce::LookAndFeel::getMouseCursorFor (component);
    }

    // ------------------------------------------------------------------
    //  Rotary knob, Vital layout: a thin value arc wrapped around a filled
    //  body, with a straight white hand pointing at the current value.
    // ------------------------------------------------------------------
    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                           float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                           juce::Slider& slider) override
    {
        ostheme::SectionScope sectionScope (slider);   // this paint's region (Theme.h)
        const juce::Colour accent  = slider.findColour (juce::Slider::rotarySliderFillColourId);
        const juce::Colour accent2 = slider.findColour (juce::Slider::thumbColourId);
        const juce::Rectangle<float> area ((float) x, (float) y, (float) width, (float) height);

        drawDial (g, area, sliderPos, rotaryStartAngle, rotaryEndAngle, accent, accent2,
                  slider.isMouseOverOrDragging (true) || slider.isMouseButtonDown(), true);
    }

    static void drawDial (juce::Graphics& g, juce::Rectangle<float> area, float sliderPos,
                          float rotaryStartAngle, float rotaryEndAngle, juce::Colour accent,
                          juce::Colour accent2, bool live, bool showHand)
    {
        // Clamp the drawn size so every knob renders the same diameter no matter
        // how wide its layout cell happens to be.
        const float size = juce::jmin (juce::jmin (area.getWidth(), area.getHeight()), 94.0f);
        if (size < 14.0f)
            return;

        const float centreX = area.getCentreX();
        const float centreY = area.getCentreY();

        // ---- neumorphic path ------------------------------------------------
        //  A raised disc with the value arc outside it, instead of a dark ball
        //  with an arc wrapped around it. The two are the same information drawn
        //  as two different objects: this one has no outline anywhere, which is
        //  the whole point of the style - if a knob has a visible border, the
        //  lighting has failed and the border is covering for it.
        if (osui::neu::on())
        {
            const float R = size * 0.5f;
            const float thickness = juce::jmax (2.5f, size * 0.085f);
            const float arcRadius = R - thickness * 0.5f;
            const float angle = rotaryStartAngle
                              + juce::jlimit (0.0f, 1.0f, sliderPos) * (rotaryEndAngle - rotaryStartAngle);

            auto arcStroke = [&g] (const juce::Path& p, juce::Colour c, float w)
            {
                g.setColour (c);
                g.strokePath (p, juce::PathStrokeType (w, juce::PathStrokeType::curved,
                                                          juce::PathStrokeType::rounded));
            };

            // 1. the full sweep, as a groove rather than as an unlit ring
            {
                juce::Path p;
                p.addCentredArc (centreX, centreY, arcRadius, arcRadius, 0.0f,
                                 rotaryStartAngle, rotaryEndAngle, true);
                arcStroke (p, oslaf::kArcUnselect, thickness);
            }

            // 2. the travelled part
            if (std::abs (angle - rotaryStartAngle) > 0.004f)
            {
                juce::Path p;
                p.addCentredArc (centreX, centreY, arcRadius, arcRadius, 0.0f,
                                 rotaryStartAngle, angle, true);
                if (live)
                    arcStroke (p, accent.withAlpha (0.22f), thickness * 2.2f);

                juce::ColourGradient grad (accent,  centreX, centreY - arcRadius,
                                           accent2, centreX, centreY + arcRadius, false);
                g.setGradientFill (grad);
                g.strokePath (p, juce::PathStrokeType (thickness, juce::PathStrokeType::curved,
                                                                  juce::PathStrokeType::rounded));
            }

            // 3. the body, raised off the panel
            const float bodyR = juce::jmax (4.0f, arcRadius - thickness * 1.15f);
            osui::neu::raisedDisc (g, { centreX - bodyR, centreY - bodyR,
                                        bodyR * 2.0f, bodyR * 2.0f },
                                   oslaf::kRotaryBody.brighter (live ? 0.05f : 0.0f), 0.85f);

            // 4. the hand. It takes the module's colour while the knob is live,
            //    which is the only hover feedback the style allows - a highlight
            //    drawn as a lighting change would look like the light moved.
            if (showHand)
            {
                const float inner = bodyR * 0.20f;
                const float outer = bodyR * 0.76f;
                juce::Path hand;
                hand.startNewSubPath (centreX + inner * std::sin (angle), centreY - inner * std::cos (angle));
                hand.lineTo          (centreX + outer * std::sin (angle), centreY - outer * std::cos (angle));
                g.setColour (live ? accent : juce::Colour (oslaf::kHand));
                g.strokePath (hand, juce::PathStrokeType (juce::jmax (2.0f, size * 0.058f),
                                                          juce::PathStrokeType::curved,
                                                          juce::PathStrokeType::rounded));
            }
            return;
        }

        // ---- flat path: everything from here down is the stock drawing ------
        const float thickness = juce::jmax (2.0f, size * 0.052f);
        const float arcRadius = size * 0.5f - thickness * 0.5f;
        const float angle = rotaryStartAngle
                          + juce::jlimit (0.0f, 1.0f, sliderPos) * (rotaryEndAngle - rotaryStartAngle);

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
                                       oslaf::kRotaryBody.darker (juce::Colour (oslaf::kRotaryBody).getPerceivedBrightness() > 0.5f ? 0.06f : 0.26f),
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
        if (showHand)
        {
            const float inner = bodyRadius * 0.22f;
            const float outer = bodyRadius * 0.76f;
            juce::Path hand;
            hand.startNewSubPath (centreX + inner * std::sin (angle), centreY - inner * std::cos (angle));
            hand.lineTo          (centreX + outer * std::sin (angle), centreY - outer * std::cos (angle));
            g.setColour (live ? accent : juce::Colour (oslaf::kHand));
            g.strokePath (hand, juce::PathStrokeType (juce::jmax (1.8f, size * 0.060f),
                                                      juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));
        }
    }

    // ------------------------------------------------------------------
    juce::Label* createSliderTextBox (juce::Slider& slider) override
    {
        auto* label = juce::LookAndFeel_V4::createSliderTextBox (slider);
        label->setFont (osui::uifont::font (10.5f, true));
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
        label->setFont (osui::uifont::font (10.0f));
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
        //  124, not 100. A module column's captionless dropdown is 110px wide
        //  (SHAPE's two type boxes) and fell on the stock side of the old
        //  threshold: a 30px arrow and a 16pt face in 110px, which is how
        //  "FM<-Smp" ended up pressed against the arrow. Under 124 the compact
        //  rule applies - 10pt face, 17px arrow - and the word fits.
        if (box.getWidth() >= 124)
        {
            juce::LookAndFeel_V4::positionComboBoxText (box, label);
            return;
        }

        //  14, not 17: the arrow was moved in from width-11 to width-9 (see
        //  drawComboBox), so the strip it needs is 9 on the right rather than
        //  12 - the extra three go to the word, which is what was being
        //  ellipsised. The left inset is 6, not 3, so that a centred value is
        //  centred in the box the reader sees and not in a label that starts
        //  three pixels from the rim and ends fourteen from it.
        constexpr int kArrowW = 14;
        label.setBounds (6, 1,
                         juce::jmax (14, box.getWidth() - 6 - kArrowW),
                         box.getHeight() - 2);
        label.setFont (osui::uifont::font (10.0f));
    }

    juce::Font getTextButtonFont (juce::TextButton& b, int buttonHeight) override
    {
        const float h = juce::jmin (12.5f, (float) buttonHeight * 0.52f);

        //  The embedded faces are Latin subsets and a typeface built from
        //  BinaryData gets no glyph fallback (measured on the startup card,
        //  2026-12-06) - so a button whose text carries CJK (the localized
        //  CONTINUE, the SETTINGS editor's Chinese labels) must ask the OS
        //  for its face, exactly like StartupCard's painted strings do.
        for (const auto c : b.getButtonText())
            if ((juce::uint32) c >= 0x2E80)
               #if JUCE_LINUX
                return juce::Font (juce::FontOptions ("Noto Sans CJK SC", h, juce::Font::bold));
               #else
                return juce::Font (juce::FontOptions ("Microsoft YaHei", h, juce::Font::bold));
               #endif

        return osui::uifont::font (h, b.getProperties().getWithDefault ("barFace", "").toString() != "quiet");
    }

    // ------------------------------------------------------------------
    //  The three surfaces JUCE draws in windows of its own.
    //
    //  A menu, an alert and a tooltip's text are not painted by any of our
    //  components, so none of the call sites that go through uifont::font
    //  reaches them - and what they fell back to was not merely another family,
    //  it was another design: FontOptions(17) with no family name for a menu,
    //  FontOptions(13, bold) for a tooltip, and LookAndFeel_V4's dark colour
    //  scheme underneath both. Measured on the SKIN menu before this existed:
    //  a #2f3438 plate in 17px Arial, opened over a #e9edf3 interface.
    //
    //  A PopupMenu is still MADE of this: its window is a top-level component
    //  and resolves the *desktop* LookAndFeel rather than the editor's, so the
    //  font below is only half the answer - the other half is that every menu
    //  has to be told which LookAndFeel to use. That is no longer written at
    //  each call site: ui/Menu.h does it once, and every popup in the editor
    //  opens through it.
    juce::Font getPopupMenuFont() override
    {
        return osui::uifont::font (11.5f);
    }

    //  ------------------------------------------------------------------
    //  One row height for every menu, because nothing ever set one.
    //
    //  The font was already the same everywhere (above), but the rows were
    //  not, and the mechanism is a single line inside JUCE:
    //
    //      juce_LookAndFeel_V2.cpp:1301  ->  .withStandardItemHeight (label.getHeight())
    //      juce_LookAndFeel_V2.cpp:886   ->  idealHeight = standardMenuItemHeight
    //      juce_LookAndFeel_V2.cpp:889   ->  idealWidth  = textWidth + idealHeight * 2
    //
    //  A ComboBox hands its own height in as the row height, so the row was
    //  whatever the cell happened to be - and the width then followed from the
    //  row, which is why the same 11.5px face looked like two different sizes
    //  and why the same list padding was 24px in one menu and 64px in another.
    //  Measured over the six menus in the report: rows of 32, 32, 32, 20 and 17
    //  px, in three different paddings, from one font.
    //
    //  Overriding the *ideal size* rather than the options is deliberate: the
    //  options hook only covers ComboBoxes, while every popup in the editor -
    //  the bars' library lists, the matrix's source menus, the curve editors'
    //  right-click menus - measures itself through this function.
    //
    //  The caller's height is ignored on purpose. A 30px mod box and a 17px
    //  sync box now draw the same 22px rows, which is also what makes the
    //  menus that are reached from *different* controls on the same row line up.
    static constexpr int kMenuItemHeight      = 22;
    static constexpr int kMenuSeparatorHeight = 9;

    //  Left+right breathing room, in addition to the slot drawPopupMenuItem
    //  reserves for a tick. That slot is `(height - 2) / 1.3` rounded, i.e. the
    //  space a tick shape needs, and it is reserved for every item whether it
    //  is ticked or not - which is what keeps ticked and unticked labels on one
    //  left edge. The width has to include it or a long item is squeezed by
    //  drawFittedText instead of being given a wider menu.
    static constexpr int kMenuItemTextInset = 10;

    void getIdealPopupMenuItemSizeWithOptions (const juce::String& text, bool isSeparator,
                                               int, int& idealWidth, int& idealHeight,
                                               const juce::PopupMenu::Options&) override
    {
        if (isSeparator)
        {
            idealWidth  = 50;
            idealHeight = kMenuSeparatorHeight;
            return;
        }

        const int tickSlot = juce::roundToInt ((float) (kMenuItemHeight - 2) / 1.3f);

        idealHeight = kMenuItemHeight;
        idealWidth  = juce::GlyphArrangement::getStringWidthInt (getPopupMenuFont(), text)
                        + tickSlot + 2 * kMenuItemTextInset;
    }

    void drawPopupMenuBackgroundWithOptions (juce::Graphics& g, int width, int height,
                                             const juce::PopupMenu::Options&) override
    {
        g.fillAll (findColour (juce::PopupMenu::backgroundColourId));
        g.setColour (oslaf::kHeadingText.withAlpha (0.22f));
        g.drawRect (0, 0, width, height);
    }

    void drawPopupMenuItemWithOptions (juce::Graphics& g, const juce::Rectangle<int>& area,
                                       bool highlighted, const juce::PopupMenu::Item& item,
                                       const juce::PopupMenu::Options& options) override
    {
        // Keep JUCE's icon, shortcut, submenu and custom-colour layout intact.
        if (item.isSectionHeader || item.customComponent || item.image || item.subMenu
            || item.shortcutKeyDescription.isNotEmpty() || item.colour != juce::Colour())
        {
            juce::LookAndFeel_V4::drawPopupMenuItemWithOptions (g, area, highlighted, item, options);
            return;
        }
        if (item.isSeparator)
        {
            g.setColour (oslaf::kHeadingText.withAlpha (0.15f));
            g.drawHorizontalLine (area.getCentreY(), area.getX() + 8.0f, area.getRight() - 8.0f);
            return;
        }
        const auto* owner = options.getTopLevelTargetComponent();
        const auto accent = owner && owner->isColourSpecified (juce::ComboBox::arrowColourId)
            ? owner->findColour (juce::ComboBox::arrowColourId) : juce::Colour (oslaf::kOsc);
        const bool hot = highlighted && item.isEnabled;
        if (hot || item.isTicked)
        {
            g.setColour (accent.withAlpha (hot ? 0.19f : 0.09f));
            g.fillRoundedRectangle (area.toFloat().reduced (3.0f, 1.0f), 3.0f);
        }
        const float alpha = item.isEnabled ? 1.0f : 0.46f;
        if (item.isTicked)
        {
            const float x = area.getX() + 8.0f, y = (float) area.getCentreY();
            juce::Path check;
            check.startNewSubPath (x, y);
            check.lineTo (x + 2.5f, y + 2.5f);
            check.lineTo (x + 7.5f, y - 3.0f);
            g.setColour (ostheme::inkOn (oslaf::kWidgetBg, accent, alpha));
            g.strokePath (check, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
        }
        g.setColour (oslaf::kHeadingText.withAlpha (alpha));
        g.setFont (getPopupMenuFont());
        g.drawText (item.text, area.withTrimmedLeft (22).withTrimmedRight (8),
                    juce::Justification::centredLeft, true);
    }

    juce::Font getAlertWindowFont() override
    {
        return osui::uifont::font (12.0f);
    }

    //  A call-out box is the third surface JUCE draws in a window of its own,
    //  and V4's version of it is the dark scheme's: a black shadow at 0.7 alpha
    //  through an 8px blur, then the widget background and a 2px outline on top.
    //  Around a light plate that reads as a *hard black rim*, because the
    //  bubble path is the content expanded by 4.5px and the plate's own window is
    //  only as big as the path plus the 20px arrow margin - so the blur has
    //  nowhere to fall and the part that lands inside the window is the densest
    //  part of it. Measured on the TRANSPOSE SNAP call-out: the ring around the
    //  plate ran #000000 to #2a2a2a.
    //
    //  Same plate as everything else here, with a shadow light enough to read as
    //  depth rather than as a border.
    void drawCallOutBoxBackground (juce::CallOutBox& box, juce::Graphics& g,
                                   const juce::Path& path, juce::Image& cachedImage) override
    {
        if (cachedImage.isNull())
        {
            cachedImage = juce::Image (juce::Image::ARGB, box.getWidth(), box.getHeight(), true);
            juce::Graphics shadowGraphics (cachedImage);
            juce::DropShadow (juce::Colours::black.withAlpha (0.16f), 7, { 0, 3 })
                .drawForPath (shadowGraphics, path);
        }

        g.drawImageAt (cachedImage, 0, 0);

        g.setColour (oslaf::kTextBg);
        g.fillPath (path);
        g.setColour (oslaf::kBody.withAlpha (0.75f));
        g.strokePath (path, juce::PathStrokeType (1.0f));
    }

    //  V2's 9px is the dark scheme's roundness on a 20px border. 6 matches the
    //  panels underneath it.
    float getCallOutBoxCornerSize (const juce::CallOutBox&) override
    {
        return 6.0f;
    }

    // The editor owns this LookAndFeel. Positions are in editor coordinates,
    // outside the transformed body, just like the TooltipWindow itself.
    void setTipAnchor (juce::Rectangle<int> control, juce::Rectangle<int> readout)
    {
        tipAnchor_ = control;
        tipAvoid_ = readout;
    }

    struct TipLayout
    {
        juce::TextLayout title, detail, value;
        int width = 0, height = 0;
        static constexpr int shade = 3, padX = 8, padY = 5;

        explicit TipLayout (const juce::String& text)
        {
            const auto first = text.upToFirstOccurrenceOf ("\n", false, false);
            const bool heading = first.length() <= 54;
            const bool field = heading && (first.startsWith ("LFO ") || first.startsWith ("RND "))
                             && first.containsChar ('\t');
            auto layout = [] (juce::TextLayout& out, const juce::String& str, float size,
                              bool bold, juce::Colour colour)
            {
                if (str.isEmpty()) return;
                juce::AttributedString line;
                line.setJustification (juce::Justification::topLeft);
                line.append (str, osui::uifont::font (size, bold), colour);
                out.createLayoutWithBalancedLineLengths (line, 400.0f);
            };
            if (heading)
                layout (title, field ? first.upToFirstOccurrenceOf ("\t", false, false) : first,
                        11.5f, true, oslaf::kHeadingText);
            if (field)
                layout (value, first.fromFirstOccurrenceOf ("\t", false, false), 11.5f, true,
                        ostheme::colourFor (first.startsWith ("LFO") ? ostheme::ColorId::accentLfo
                                                                     : ostheme::ColorId::accentRandom));
            layout (detail, heading ? text.fromFirstOccurrenceOf ("\n", false, false) : text,
                    11.0f, false, oslaf::kBodyText);
            const float top = juce::jmax (title.getHeight(), value.getHeight());
            width = (int) std::ceil (juce::jmax (detail.getWidth(), title.getWidth()
                    + (field ? 16.0f + value.getWidth() : 0.0f))) + 2 * (padX + shade);
            height = (int) std::ceil (top + detail.getHeight()
                    + (top > 0 && detail.getHeight() > 0 ? 2.0f : 0.0f)) + 2 * (padY + shade);
        }
    };

    juce::Rectangle<int> getTooltipBounds (const juce::String& text, juce::Point<int> pos,
                                           juce::Rectangle<int> parent) override
    {
        const TipLayout tip (text);
        const auto target = tipAnchor_.isEmpty() ? juce::Rectangle<int> (pos.x, pos.y, 1, 1) : tipAnchor_;
        int x = target.getCentreX() - tip.width / 2;
        if (tip.value.getWidth() > 0)
            x = target.getCentreX() < parent.getCentreX() ? target.getX() : target.getRight() - tip.width;
        const int above = target.getY() - tip.height - 2;
        const int below = target.getBottom() + 3;
        auto area = juce::Rectangle<int> (tip.width, tip.height);
        for (int y : { above, below, tipAvoid_.getY() - tip.height - 2, tipAvoid_.getBottom() + 2 })
        {
            auto candidate = area.withPosition (x, y).constrainedWithin (parent);
            if (candidate.getY() == y && ! candidate.intersects (tipAvoid_)
                && ! candidate.contains (pos)) return candidate;
        }
        return area.withPosition (x, pos.y > parent.getCentreY() ? pos.y - tip.height - 6 : pos.y + 14)
                   .constrainedWithin (parent);
    }

    void drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height) override
    {
        TipLayout tip (text);
        const auto plate = juce::Rectangle<float> ((float) width, (float) height).reduced (TipLayout::shade);
        juce::Path shape;
        shape.addRoundedRectangle (plate, 4.0f);
        juce::DropShadow (juce::Colours::black.withAlpha (0.16f), 3, { 0, 1 }).drawForPath (g, shape);
        g.setColour (findColour (juce::TooltipWindow::backgroundColourId).withAlpha (1.0f));
        g.fillPath (shape);
        g.setColour (oslaf::kBodyText.withAlpha (0.30f));
        g.drawRoundedRectangle (plate.reduced (0.5f), 4.0f, 1.0f);
        auto body = plate.reduced (TipLayout::padX, TipLayout::padY);
        const float top = juce::jmax (tip.title.getHeight(), tip.value.getHeight());
        if (top > 0)
        {
            auto line = body.removeFromTop (top);
            tip.title.draw (g, line);
            if (tip.value.getWidth() > 0)
                tip.value.draw (g, line.removeFromRight (tip.value.getWidth()));
            body.removeFromTop (2.0f);
        }
        if (! body.isEmpty()) tip.detail.draw (g, body);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& button,
                               const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override
    {
        ostheme::SectionScope sectionScope (button);   // this paint's region (Theme.h)
        // ---- how this button carries its face ---------------------------------
        //  A property rather than a subclass, because the buttons that want one
        //  are plain juce::TextButtons declared in a header this file does not
        //  own. Two values, and both say the same thing: not every pixel on the
        //  bar is a control of the same weight.
        //
        //   segment  a lit patch only while hovered or pressed, flat even under
        //            neu. The preset group's two arrows sit inside one recessed
        //            body drawn by PresetBar::paint; a raised arrow would be a
        //            second object inside that body. What lifts is the segment.
        //   quiet    the bar's own face, but only while hovered or pressed.
        //            SKIN and SIZE are the third tier here: they are present,
        //            they answer to the mouse, and at rest they are words.
        const auto barFace = button.getProperties().getWithDefault ("barFace", "").toString();

        if (barFace == "segment")
        {
            if (! shouldDrawButtonAsHighlighted && ! shouldDrawButtonAsDown)
                return;

            //  reduced (2, 3) rather than (1, 1): the segment sits inside the
            //  body with air around it, so the lit patch never touches the
            //  body's own edges and never reads as a second groove.
            g.setColour (backgroundColour.withMultipliedAlpha (shouldDrawButtonAsDown ? 1.0f : 0.8f));
            g.fillRoundedRectangle (button.getLocalBounds().toFloat().reduced (2.0f, 3.0f), 4.0f);
            return;
        }

        if (barFace == "quiet" && ! shouldDrawButtonAsHighlighted && ! shouldDrawButtonAsDown)
            return;

        // ---- pressed without a mouse ------------------------------------------
        //  MASCOT is pressed for as long as its window is up, so "on" and "held
        //  down" are the same drawing rather than a second colour. That is what
        //  lets the one window-level toggle on the bar stop borrowing the accent
        //  the one patch-level switch already means (PresetBar::updateMascotButton).
        const bool pressedWithoutMouse = ! shouldDrawButtonAsDown
                                      && (bool) button.getProperties().getWithDefault ("barPressed", false);
        const bool pressedIn = shouldDrawButtonAsDown || pressedWithoutMouse;

        // ---- neumorphic path: pressed is the same object, lit from the other
        //      side. That is the only "state" the style can express, so it is
        //      what carries a press.
        if (osui::neu::on())
        {
            auto base = backgroundColour;
            //  A body that is pressed *without* the mouse has to sit a shade
            //  below the bar, or it is not a body at all: under neu the bar's
            //  own face is the same value as the bar itself (barButtonFace), so
            //  flipping the two 1px edges would be the entire difference and the
            //  state would be invisible - measured, not assumed: the fill came
            //  out at exactly #E8ECF4, the bar's own colour.
            //
            //  A mouse press keeps the exact face it was drawn with: it is
            //  momentary and the pointer is there to say so.
            if (pressedWithoutMouse)
                base = base.darker (0.10f);

            //  Hover is the face coming toward the ink one step - the same rule
            //  paintBarButtonFace uses for the bar's own controls (0.045 rest,
            //  0.10 hover, 0.16 held). Without it the neu path only ever drew
            //  two states (raised, inset), so every TextButton on a neu skin was
            //  silent under the pointer while the hand-drawn buttons beside it
            //  lit up - the split UX-003 closes. Mixing toward the text colour
            //  rather than brightening keeps the step visible on a light skin
            //  and a dark one alike.
            if (button.isEnabled() && shouldDrawButtonAsHighlighted && ! pressedIn)
                base = base.interpolatedWith (juce::Colour (oslaf::kHeadingText), 0.09f);

            if (! button.isEnabled())
                base = base.withMultipliedAlpha (0.5f);

            const auto r = button.getLocalBounds().toFloat().reduced (1.0f);
            if (pressedIn)
                osui::neu::inset (g, r, 5.0f, base, 0.6f);
            else
                osui::neu::raised (g, r, 5.0f, base, 0.6f);
            return;
        }

        auto base = backgroundColour;
        if (button.isEnabled())
        {
            //  Flat has no shadow, so a press cannot be "pushed in" - it is the
            //  face going darker, and the border below is what keeps that apart
            //  from "disabled". The down state keeps its old brighter face: only
            //  the new pressed-without-a-mouse case is added here.
            if (shouldDrawButtonAsDown)             base = base.brighter (0.22f);
            else if (pressedIn)                     base = base.darker (0.10f);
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
        ostheme::SectionScope sectionScope (button);   // this paint's region (Theme.h)
        const bool selected = button.getToggleState();
        const bool hot = isMouseOver || isMouseDown;
        const bool raised = osui::neu::on();
        const auto area = button.getLocalBounds().toFloat().reduced (2.0f, 2.0f);
        if (selected && raised)
            osui::neu::raised (g, area, 5.0f, oslaf::kWidgetBg, 0.65f);
        if (selected || hot)
        {
            g.setColour (oslaf::kOsc.withAlpha (selected ? 0.13f : 0.07f));
            g.fillRoundedRectangle (area, 5.0f);
        }
        if (selected)
        {
            const float width = juce::jmin (area.getWidth() * 0.65f, 48.0f);
            g.setColour (oslaf::kOsc);
            g.fillRoundedRectangle (area.getCentreX() - width * 0.5f, area.getBottom() - 2.0f,
                                    width, 2.5f, 1.25f);
        }
        g.setColour (selected || hot ? juce::Colour (oslaf::kHeadingText)
                                     : oslaf::kBodyText.withAlpha (0.84f));
        g.setFont (getTabButtonFont (button, (float) button.getHeight()));
        g.drawText (button.getButtonText().toUpperCase(), area.reduced (4, 0).toNearestInt(),
                    juce::Justification::centred);
    }

    juce::Font getTabButtonFont (juce::TabBarButton& button, float height) override
    {
        return osui::uifont::font (juce::jmin (kTabLabelHeight, height * 0.52f), button.getToggleState());
    }

    int getTabButtonBestWidth (juce::TabBarButton& button, int tabDepth) override
    {
        //  A tab takes its equal share of the bar, and the label is a floor on
        //  that share rather than the thing the share is derived from.
        //
        //  The previous shape asked for a fixed base (depth * 3, then 2.7) and
        //  let the label raise it. Measured on the tenth tab: every cell came
        //  out 64 wide - the base was 64 and only MODULES, whose label needed
        //  66, asked for more - so ten tabs occupied 650 of the bar's 1060 and
        //  left 410 of empty strip on the right. Nine tabs before the MATCH tab
        //  went in filled the bar; the tenth changed the strip from "spread
        //  across" to "parked on the left", and no label was the reason.
        //
        //  Equal shares are also what the old nine-tab strip really was, only
        //  by accident: 1060 / 9 asked ~117 and the base never bound. So this
        //  keeps the look that was there and makes it hold for any count: the
        //  share shrinks as tabs arrive, instead of the strip growing a tail.
        //
        //  Two clamps, in this order. The label floor is what keeps a word
        //  whole - MODULES needs 66 at this font, and a share below that would
        //  ellipsize it, which is how a strip gains a tab and loses a word.
        //  The ceiling keeps a three-tab bar from asking 353 each.
        //
        //  The font comes from a stated height, not from button.getHeight():
        //  the bar asks for widths while it is laying out, and a height that is
        //  still zero there would collapse the font and make every label
        //  measure as nothing.
        // Reserve both weights up front so selection never moves a neighbouring tab.
        const auto text = button.getButtonText().toUpperCase();
        const int labelWidth = 16 + juce::jmax (osui::uifont::font (kTabLabelHeight, false).getStringWidth (text),
                                                osui::uifont::font (kTabLabelHeight, true).getStringWidth (text));

        if (auto* bar = dynamic_cast<juce::TabbedButtonBar*> (button.getParentComponent()))
        {
            const int tabs = juce::jmax (1, bar->getNumTabs());
            const int width = bar->getWidth();

            //  Width is 0 while the tabs are being added, which is why the
            //  fallback below has to be sane on its own.
            if (width > 0)
                return juce::jlimit (juce::jmax (64, labelWidth), kTabMaxWidth, width / tabs);
        }

        return juce::jmax (96, labelWidth);
    }

    static void selectorPlate (juce::Graphics& g, juce::Rectangle<float> box,
                               juce::Colour accent, bool hot, float alpha = 1.0f)
    {
        const auto ink = juce::Colour (oslaf::kHeadingText);
        const auto base = juce::Colour (oslaf::kWidgetBg).overlaidWith (ink.withAlpha (0.045f));
        g.setColour ((hot ? base.overlaidWith (accent.withAlpha (0.13f)) : base).withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (box, 3.5f);
        g.setColour ((hot ? accent.withAlpha (0.78f) : ink.withAlpha (0.18f)).withMultipliedAlpha (alpha));
        g.drawRoundedRectangle (box.reduced (0.5f), 3.0f, 1.0f);
    }

    static void selectorCaret (juce::Graphics& g, float x, float y,
                               juce::Colour accent, bool hot, float alpha = 1.0f)
    {
        juce::Path path;
        path.startNewSubPath (x - 2.7f, y - 1.3f);
        path.lineTo (x, y + 1.4f);
        path.lineTo (x + 2.7f, y - 1.3f);
        g.setColour ((hot ? accent : oslaf::kHeadingText.withAlpha (0.76f)).withMultipliedAlpha (alpha));
        g.strokePath (path, juce::PathStrokeType (1.35f, juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded));
    }

    void drawComboBox (juce::Graphics& g, int width, int height, bool down,
                       int, int, int, int, juce::ComboBox& box) override
    {
        ostheme::SectionScope scope (box);
        const bool hot = box.isEnabled() && (down || box.isMouseOver (true) || box.isPopupActive()
                                              || box.hasKeyboardFocus (true));
        const auto accent = box.findColour (juce::ComboBox::arrowColourId);
        const float alpha = box.isEnabled() ? 1.0f : 0.48f;
        selectorPlate (g, { 0, 0, (float) width, (float) height }, accent, hot, alpha);
        selectorCaret (g, width - 8.0f, height * 0.5f, accent, hot, alpha);
    }

    void fillTextEditorBackground (juce::Graphics& g, int width, int height,
                                   juce::TextEditor& ed) override
    {
        ostheme::SectionScope sectionScope (ed);   // this paint's region (Theme.h)
        if (osui::neu::on())
        {
            osui::neu::inset (g,
                              juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f),
                              3.0f,
                              ed.findColour (juce::TextEditor::backgroundColourId), 0.45f);
            return;
        }

        juce::LookAndFeel_V4::fillTextEditorBackground (g, width, height, ed);
    }

    void drawTextEditorOutline (juce::Graphics& g, int width, int height,
                                juce::TextEditor& ed) override
    {
        ostheme::SectionScope sectionScope (ed);   // this paint's region (Theme.h)
        // The groove's own rim is the edge. Drawing the stock outline on top of
        // it puts a hard line around a recess that has already been described
        // twice, and it is the line, not the recess, that then reads.
        if (osui::neu::on())
            return;

        juce::LookAndFeel_V4::drawTextEditorOutline (g, width, height, ed);
    }

private:
    juce::Rectangle<int> tipAnchor_, tipAvoid_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ErraSynthLookAndFeel)
};
