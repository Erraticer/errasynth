#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "NeuStyle.h"
#include "MidiKeyLabels.h"
// For the six colours and the section tag below. ErraSynthTheme.h is the
// palette table and pulls in ErraSynthLookAndFeel.h with it; it knows nothing
// about this file, so there is no cycle.
#include "ErraSynthTheme.h"

// ============================================================================
//  The keyboard, in this skin.
//
//  It was the last thing in the window still drawn by somebody else.
//  juce::MidiKeyboardComponent paints its own keys through two virtuals, which
//  means the LookAndFeel has no say in them and neither does a skin - so a key
//  was the one control the theme could not reach. Overriding the two is the
//  whole change: everything else about this class is the JUCE one, which is
//  deliberate. Note tracking, the mouse behaviour, the computer-keyboard
//  mapping, the scroll buttons and the MPE paths all stay exactly as they are,
//  because none of them are what a skin is allowed to touch.
//
//  White keys are raised tiles and black keys are raised caps, which is what the
//  reference does. A *held* key goes the other way and presses in, which is the
//  only way this style can say "down" - and the reason the seam between two
//  white keys is the tiles' own edges rather than a drawn line is that the
//  keyboard should read as one padded surface and not as a grid with rules.
//
//  The shading here is deliberately shallow (0.35 of the skin's depth). A
//  horizontal keyboard is up to seventy-odd keys, each shading twice, and at
//  23px a key the eye reads the row and not the key: full-depth shading per key
//  costs several hundred fills a frame to say something nobody is looking at.
// ============================================================================
namespace osui
{
    // ========================================================================
    //  Everything a keyboard has to be told before it looks like this editor's.
    //
    //  Six colours, a section tag and a key width - and one list rather than
    //  two. The piano under the pages and the sampler's zone overlay are both
    //  MidiKeyboardComponents standing in the same window; two keyboards that
    //  disagree about what a black key is, or how wide a white one is, are two
    //  keyboards, and that is exactly what the overlay's band used to look like
    //  when it drew its own.
    //
    //  The tag matters as much as the colours: NeuKeyboard's own drawWhiteNote
    //  opens a SectionScope on `*this`, so a keyboard with no section reads the
    //  page's palette rather than the keyboard's, and one shade of grey is
    //  enough to notice.
    // ========================================================================
    inline void dressKeyboard (juce::MidiKeyboardComponent& k)
    {
        k.setOctaveForMiddleC (midiKey::middleCOctave);
        ostheme::tagSection (k, ostheme::SectionId::keyboard);

        ostheme::skinColour (k, juce::MidiKeyboardComponent::whiteNoteColourId, kKeyWhite);
        ostheme::skinColour (k, juce::MidiKeyboardComponent::blackNoteColourId, kKeyBlack);
        // The separator is not a keyboard colour: it is the same furniture grey
        // the value readouts sit on, so it is the palette's, not the keyboard's.
        ostheme::skinColour (k, juce::MidiKeyboardComponent::keySeparatorLineColourId, oslaf::kTextBg);
        ostheme::skinColour (k, juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, kAccentOsc.base, 0.30f);
        ostheme::skinColour (k, juce::MidiKeyboardComponent::keyDownOverlayColourId, kAccentOsc.base, 0.75f);
        ostheme::skinColour (k, juce::MidiKeyboardComponent::textLabelColourId, kKeyLabel);

        // The two octave buttons at the ends are not MidiKeyboardComponent
        // colours: they belong to KeyboardComponentBase, the class this one
        // derives from, and their ids are a different pair entirely. Missing
        // them is invisible in code - the six above look like the whole set -
        // and very visible on screen: they fall back to LookAndFeel_V4's
        // 0xffd3d3d3, which on this skin is a light-grey stub on each end of a
        // dark keybed. Measured off the running build, that stub is the last
        // part of the keyboard the skin could not reach.
        //
        // The ground takes the same furniture grey as the separator above, so
        // the strip reads as the keybed continuing rather than as two tabs
        // bolted on; the arrow takes the muted text colour, which is the
        // palette's word for "present but not the point".
        ostheme::skinColour (k, juce::KeyboardComponentBase::upDownButtonBackgroundColourId,
                             oslaf::kTextBg);
        ostheme::skinColour (k, juce::KeyboardComponentBase::upDownButtonArrowColourId,
                             kOffText);

        k.setKeyWidth (23.0f);
    }

    class NeuKeyboard : public juce::MidiKeyboardComponent
    {
    public:
        NeuKeyboard (juce::MidiKeyboardState& state, Orientation orientation)
            : juce::MidiKeyboardComponent (state, orientation)
        {
        }

        // The note the mouse just pressed *on this keyboard*, before the base
        // class plays it. Empty in every other user of this class: the
        // sampler's zone overlay is the one customer, and it needs the note
        // because a MidiKeyboardState listener cannot tell a click on this
        // keyboard from one on the piano under the pages - both go through the
        // same state, which is exactly what makes them one instrument.
        //
        // Returning normally afterwards is deliberate: the press both selects
        // and sounds. A callback that swallowed the note would make the band a
        // mute picture of a keyboard.
        std::function<void (int midiNoteNumber)> onKeyTap;

    protected:
        bool mouseDownOnKey (int midiNoteNumber, const juce::MouseEvent& e) override
        {
            if (onKeyTap != nullptr)
                onKeyTap (midiNoteNumber);

            return juce::MidiKeyboardComponent::mouseDownOnKey (midiNoteNumber, e);
        }

        // Sliding across the keys reports each one, for the same reason: the
        // band is how the root is picked, and a picker you have to lift the
        // mouse to use is a picker you stop using.
        bool mouseDraggedToKey (int midiNoteNumber, const juce::MouseEvent& e) override
        {
            if (onKeyTap != nullptr)
                onKeyTap (midiNoteNumber);

            return juce::MidiKeyboardComponent::mouseDraggedToKey (midiNoteNumber, e);
        }

        void drawWhiteNote (int midiNoteNumber, juce::Graphics& g, juce::Rectangle<float> area,
                            bool isDown, bool isOver, juce::Colour lineColour,
                            juce::Colour textColour) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            if (! neu::on())
            {
                juce::MidiKeyboardComponent::drawWhiteNote (midiNoteNumber, g, area, isDown, isOver,
                                                            lineColour, textColour);
                return;
            }

            const auto white = juce::Colour (findColour (whiteNoteColourId));
            const auto tile = area.reduced (1.0f, 0.0f);

            if (isDown)
            {
                // A held key is a groove with the finger in it, and it keeps the
                // accent it always had: `keyDownOverlay` is the editor's own
                // "this one is sounding" colour, and a skin that dropped it would
                // lose the only cue on the keyboard that is about the engine
                // rather than about the light. Darkened *and* tinted, because an
                // inset whose fill is the raised fill is an inset nobody sees.
                const auto down = juce::Colour (findColour (keyDownOverlayColourId));
                neu::inset (g, tile, 1.5f, white.overlaidWith (down), 0.35f);
            }
            else
            {
                auto fill = white;
                if (isOver)
                    fill = fill.brighter (0.30f);
                neu::raised (g, tile, 1.5f, fill, 0.35f);
            }

            const auto text = getWhiteNoteText (midiNoteNumber);
            if (text.isNotEmpty())
            {
                const float fontHeight = juce::jmin (12.0f, getKeyWidth() * 0.9f);
                //  Full alpha in both states. keyLabel at 0.85 was 2.5:1 on a
                //  white key even after the slot itself was solved to 4.5:1 -
                //  the note names were the least readable text on the screen,
                //  and they are the one thing on the keyboard a player reads.
                g.setColour (juce::Colour (textColour));
                // Set through a named Font rather than a temporary: this fork's
                // withHorizontalScale returns a reference, and chaining it off a
                // temporary is the kind of thing that compiles until the day it
                // does not.
                auto font = juce::Font (osui::uifont::font (fontHeight));
                font.setHorizontalScale (0.8f);
                g.setFont (font);

                switch (getOrientation())
                {
                    case horizontalKeyboard:
                        g.drawText (text, area.withTrimmedLeft (1.0f).withTrimmedBottom (2.0f),
                                    juce::Justification::centredBottom, false);
                        break;
                    case verticalKeyboardFacingLeft:
                        g.drawText (text, area.reduced (2.0f), juce::Justification::centredLeft, false);
                        break;
                    case verticalKeyboardFacingRight:
                        g.drawText (text, area.reduced (2.0f), juce::Justification::centredRight, false);
                        break;
                    default:
                        break;
                }
            }
        }

        void drawBlackNote (int midiNoteNumber, juce::Graphics& g, juce::Rectangle<float> area,
                            bool isDown, bool isOver, juce::Colour noteFillColour) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            if (! neu::on())
            {
                juce::MidiKeyboardComponent::drawBlackNote (midiNoteNumber, g, area, isDown, isOver,
                                                            noteFillColour);
                return;
            }

            const auto black = juce::Colour (noteFillColour);
            const auto cap = area.reduced (0.5f, 0.0f);

            if (isDown)
            {
                // Same accent cue a held white key gets. Brightening alone was
                // the obvious move and the wrong one: a black key that only got
                // lighter would read as a hover, and "sounding" is not "touched".
                const auto down = juce::Colour (findColour (keyDownOverlayColourId));
                neu::inset (g, cap, 2.0f, black.overlaidWith (down), 0.35f);
                return;
            }

            auto fill = black;
            if (isOver)
                fill = fill.brighter (0.22f);

            // The cap needs its own shading rather than the panel's: it stands on
            // a white tile, not on the page, so a shadow tinted for the page
            // would read as a dirty edge along the whole rack.
            neu::raised (g, cap, 2.0f, fill, 0.35f);

            // A hairline of light along the top, which is what stops a dark
            // rectangle from reading as a hole. Drawn as a gradient-free stroke
            // because the cap is 30px tall and a gradient across it would be
            // indistinguishable from the shadow behind it.
            g.setColour (juce::Colours::white.withAlpha (0.16f));
            g.fillRect (cap.withHeight (1.0f).reduced (2.0f, 0.0f));
        }
    };
}
