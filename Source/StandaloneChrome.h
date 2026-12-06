#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

#include "ErraSynthLookAndFeel.h"   // the palette handles this file draws with
#include "ui/UiFont.h"

// ============================================================================
//  The standalone's own window furniture.
//
//  The plugin editor is drawn by ErraSynthLookAndFeel. The *window* around it -
//  the 27px bar that carries the title, "Options", and the minimise / close
//  buttons - is not: that is a juce::DocumentWindow, and StandaloneFilterWindow
//  never gives it a look-and-feel, so it keeps LookAndFeel_V4's defaults. Four
//  of those defaults are visible at once and none of them belong to this app:
//
//    - the bar is filled with the V4 colour scheme's widgetBackground,
//      #263238 - the darkest surface on screen, on a skin whose background is
//      #e0e6ef (measured on the installed build, 2026-12-06);
//    - the close button is hard-coded 0xff9A131D red and the minimise button
//      0xffaa8811 yellow (juce_LookAndFeel_V4.cpp:162) - there is no colour id
//      to override, which is why this file supplies a button class instead;
//    - the title is drawn in the scheme's default text colour, not kHeadingText;
//    - "Options" is a stock TextButton, so it arrives with its own outline and
//      its own black text on top of all of it.
//
//  Why a second look-and-feel rather than more methods on ErraSynthLookAndFeel:
//  that one is installed on every editor in every format and painted every
//  frame. Everything here runs only in the standalone, because only the
//  standalone has a DocumentWindow above the editor - so keeping it separate
//  keeps that branch out of the VST's paint path entirely. It is also
//  stateless and never destroyed, which is what makes the editor free to be
//  torn down in any order without leaving the window with a dangling
//  look-and-feel pointer.
//
//  What deliberately does not change: the bar's height. ErraSynthEditor.cpp
//  subtracts getTitleBarHeight() when it fits the window to a display, and a
//  different number here would move every page by that much. Only the drawing
//  changes.
// ============================================================================
namespace oslaf
{
    // ------------------------------------------------------------------------
    //  One title-bar button.
    //
    //  LookAndFeel_V4 draws these through an internal class with a fixed Colour
    //  per type, so the only way to reach the colour is to supply the button.
    //  The shape is the whole state: a 1px stroke, a hair darker under the
    //  mouse, and a lit patch only while it is being used. No bevel, because
    //  the bar is 27px and a bevelled control at 27px reads as a browser.
    // ------------------------------------------------------------------------
    class ChromeTitleButton : public juce::Button
    {
    public:
        explicit ChromeTitleButton (int type)
            : juce::Button ("window"), type_ (type) {}

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const auto r = getLocalBounds().toFloat();

            if (over || down)
            {
                g.setColour (kHeadingBg.withMultipliedAlpha (down ? 1.0f : 0.65f));
                g.fillRoundedRectangle (r.reduced (5.0f, 4.0f), 3.0f);
            }

            g.setColour (kHeadingText.withAlpha (over ? 1.0f : 0.72f));

            const auto c = r.getCentre();
            const auto arm = juce::jmin (6.0f, r.getHeight() * 0.22f);

            if (type_ == juce::DocumentWindow::closeButton)
            {
                g.drawLine (c.x - arm, c.y - arm, c.x + arm, c.y + arm, 1.2f);
                g.drawLine (c.x + arm, c.y - arm, c.x - arm, c.y + arm, 1.2f);
            }
            else if (type_ == juce::DocumentWindow::minimiseButton)
            {
                g.drawLine (c.x - arm, c.y, c.x + arm, c.y, 1.2f);
            }
            else
            {
                g.drawLine (c.x - arm, c.y, c.x + arm, c.y, 1.2f);
                g.drawLine (c.x, c.y - arm, c.x, c.y + arm, 1.2f);
            }
        }

    private:
        int type_;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChromeTitleButton)
    };

    // ------------------------------------------------------------------------
    class StandaloneChromeLookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        StandaloneChromeLookAndFeel() = default;

        //  Defined after the class: a static local inside the class body would be
        //  constructed while the class is still incomplete (C2512).
        static StandaloneChromeLookAndFeel& instance();

        void drawDocumentWindowTitleBar (juce::DocumentWindow& window, juce::Graphics& g,
                                         int w, int h, int titleSpaceX, int titleSpaceW,
                                         const juce::Image* icon, bool drawTitleTextOnLeft) override
        {
            if (w <= 0 || h <= 0)
                return;

            g.setColour (kWidgetBg);
            g.fillAll();

            //  No rule of our own. ResizableWindow already draws one along the
            //  bar's bottom edge; a second pixel beside it measured as a 2px line
            //  with a lighter top half (ours at y=39, its 0xb8bfc6 at y=40), so
            //  the bar ends on the window's own line.
            const auto f = osui::uifont::font (juce::jmax (10.0f, (float) h * 0.50f));
            g.setFont (f);

            const auto textW = juce::GlyphArrangement::getStringWidthInt (f, window.getName());

            //  Same centring rule as V4, including its clamp: the buttons reserve
            //  titleSpaceX / titleSpaceW, and a title wider than that space has to
            //  stop at the edge rather than run under the close button.
            auto textX = drawTitleTextOnLeft ? titleSpaceX : (w - textW) / 2;
            textX = juce::jlimit (titleSpaceX,
                                  juce::jmax (titleSpaceX, titleSpaceX + titleSpaceW - textW),
                                  textX);

            if (icon != nullptr)
            {
                const auto iconH = static_cast<int> (f.getHeight());
                const auto iconW = icon->getWidth() * iconH / juce::jmax (1, icon->getHeight()) + 4;
                g.setOpacity (window.isActiveWindow() ? 1.0f : 0.6f);
                g.drawImageWithin (*icon, textX, (h - iconH) / 2, iconW, iconH,
                                   juce::RectanglePlacement::centred, false);
                g.setOpacity (1.0f);
                textX += iconW;
            }

            //  Full strength, and not dimmed when the window loses focus: the
            //  title is the parent of every label below it, and measured lighter
            //  than the tool bar's own button text (#868c99 at 0.9 against
            //  #4d5667) - a title quieter than the buttons it names is backwards.
            //  There is exactly one window here, so a focus shadow has nothing to
            //  distinguish it from.
            g.setColour (kHeadingText);
            g.drawText (window.getName(), textX, 0,
                        juce::jmax (0, w - textX), h,
                        juce::Justification::centredLeft, false);
        }

        juce::Button* createDocumentWindowButton (int buttonType) override
        {
            return new ChromeTitleButton (buttonType);
        }

        //  "Options" is the only button whose parent is the window itself; every
        //  other button in the process sits inside the editor, which carries
        //  ErraSynthLookAndFeel and never reaches these two methods. Testing the
        //  parent rather than the size keeps that true even if a taller button is
        //  ever added to the bar.
        static bool isWindowButton (const juce::Component& c)
        {
            auto* win = dynamic_cast<juce::DocumentWindow*> (c.getParentComponent());
            return win != nullptr && c.getBottom() <= win->getTitleBarHeight();
        }

        void drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                   const juce::Colour& backgroundColour,
                                   bool shouldDrawButtonAsHighlighted,
                                   bool shouldDrawButtonAsDown) override
        {
            if (! isWindowButton (button))
            {
                juce::LookAndFeel_V4::drawButtonBackground (g, button, backgroundColour,
                                                            shouldDrawButtonAsHighlighted,
                                                            shouldDrawButtonAsDown);
                return;
            }

            //  Quiet: at rest it is a word, and the bar is the bar. The patch
            //  under the mouse is the same one the tool bar's third tier uses.
            if (! shouldDrawButtonAsHighlighted && ! shouldDrawButtonAsDown)
                return;

            g.setColour (kHeadingBg.withMultipliedAlpha (shouldDrawButtonAsDown ? 1.0f : 0.7f));
            g.fillRoundedRectangle (button.getLocalBounds().toFloat().reduced (2.0f, 2.0f), 3.0f);
        }

        void drawButtonText (juce::Graphics& g, juce::TextButton& button,
                             bool shouldDrawButtonAsHighlighted,
                             bool shouldDrawButtonAsDown) override
        {
            if (! isWindowButton (button))
            {
                juce::LookAndFeel_V4::drawButtonText (g, button, shouldDrawButtonAsHighlighted,
                                                      shouldDrawButtonAsDown);
                return;
            }

            const auto lit = shouldDrawButtonAsHighlighted || shouldDrawButtonAsDown;
            g.setColour (kHeadingText.withAlpha (lit ? 0.95f : 0.72f));
            g.setFont (osui::uifont::font (12.0f));
            g.drawFittedText (button.getButtonText(), button.getLocalBounds(),
                              juce::Justification::centred, 1);
        }

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StandaloneChromeLookAndFeel)
    };

    inline StandaloneChromeLookAndFeel& StandaloneChromeLookAndFeel::instance()
    {
        static StandaloneChromeLookAndFeel one;
        return one;
    }
}
