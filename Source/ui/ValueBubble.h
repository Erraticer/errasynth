#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "Theme.h"

// ============================================================================
//  The floating value readout.
//
//  A train cell is 34px: a 23px dial and its caption, with nothing between
//  them. The number that used to sit under every dial has not gone away - it
//  has moved to where the hand already is, as a bubble under the caption that
//  appears while the control is hovered or held and is gone the rest of the
//  time.
//
//  It is a child of the editor's body_, not of the cell, and all three reasons
//  are load-bearing:
//
//    - a cell is 34px tall and the bubble is 30, so a child of the cell could
//      only draw it by covering the dial it describes. The reference does the
//      same thing: Serum's and Vital's readouts float over whatever is
//      underneath them, which on the row above the bottom one means the dials
//      of the row below;
//    - body_ is where the UI-scale transform lives, so a bubble hung there
//      comes out at the same scale as the dials. A desktop window - which is
//      what the TooltipWindow this could have been is - is always 100%, and
//      reads as a stranger next to a 150% dial;
//    - body_ is the tree refreshSkinTree() walks (see
//      ErraSynthEditor::applySkinChange), so every colour below is reachable
//      by a .erratheme the moment it is loaded.
//
//  Colours are slots and not literals, which is what makes "follow the theme"
//  mean something rather than being a description of one screenshot:
//
//    plate   kWidgetBg    the popup surface - what PopupMenu and the tooltip
//                         already use, so a bubble sits with the rest of the
//                         window's floating furniture
//    name    kBodyText    parameter label
//    number  kHeadingText primary reading, with a module-coloured mark
//    shape   neu::raised  corner, rim, and whether there is a rim at all come
//                         from the skin: flat draws a flat box with an outline,
//                         neu draws a plate standing off the surface, at
//                         whatever radius and depth the skin states
// ============================================================================
namespace osui
{
    class ValueBubble : public juce::Component,
                        public ostheme::SkinAware
    {
    public:
        // Local ids, deliberately outside the 0x1000xxx range JUCE's own
        // widgets use: a colour id that collides with a LookAndFeel entry is a
        // colour a parent can answer for us, and these four are ours.
        enum ColourIds { plateColourId = 0x6501, nameColourId, edgeColourId, valueColourId };

        ValueBubble()
        {
            // Never a mouse target. The bubble covers the dials of the row
            // below when it is up, and those dials have to keep their own
            // clicks - which is also why putting it in body_ costs the layout
            // nothing.
            setInterceptsMouseClicks (false, false);
            setWantsKeyboardFocus (false);
            setVisible (false);
            refreshSkinColours();
        }

        // SkinAware as well as skinColour(), and the two are not redundant.
        // The three slots below are restored by the tree walk for free. The
        // number is not one of them: its colour is a handle handed in per show
        // (see showFor), so a skin that moves an oscillator's accent moves the
        // bubble's text through a path that recorded nothing - and without this
        // the plate would come back repainted and the number would not.
        void refreshSkinColours() override
        {
            ostheme::skinColour (*this, plateColourId, kWidgetBg);
            ostheme::skinColour (*this, nameColourId,  kBodyText);
            ostheme::skinColour (*this, valueColourId, kHeadingText);
            ostheme::skinColour (*this, edgeColourId,  kBodyText);
            repaint();
        }

        // Puts the reading up under `anchor` - the cell's caption label, which
        // is what "under the label" is measured from - and reports whether the
        // bubble took it.
        //
        // The answer matters: a cell that was refused (see beginHold) must not
        // believe its number is on screen, or it will spend its 20Hz tick
        // refreshing a reading that belongs to someone else.
        //
        // `accent` is the handle rather than a resolved colour: it is converted
        // in paint(), so a dial whose module accent the skin just moved shows
        // the new one without this component knowing it happened.
        bool showFor (const juce::Component& anchor, const juce::String& name,
                      const juce::String& value, ostheme::ThemeColour accent)
        {
            auto* host = getParentComponent();
            if (host == nullptr || ! mayShowFor (anchor))
                return false;

            // A different control is a different reading: whatever the last one
            // left behind is dropped so the width is measured afresh rather than
            // inherited. Within one reading the width only ever grows - see
            // measure().
            if (anchor_ != &anchor)
            {
                anchor_ = &anchor;
                name_ = value_ = juce::String();
                plateW_ = 0;
            }

            accent_ = accent;

            if (name_ != name || value_ != value)
            {
                name_ = name;
                value_ = value;
                measure();

                // setBounds below is a no-op when the plate did not change size,
                // and the number changing is exactly the case where it does not:
                // a repaint is the only thing that picks the new digits up.
                repaint();
            }

            // The caption's rectangle in the *parent's* space - the same space
            // setBounds below is in. Asked of JUCE rather than worked out from
            // the numbers: the cell sits under body_'s UI-scale transform, and
            // on a page that scrolls it sits under a viewport as well, and
            // nothing here knows about either.
            //
            // `host->`, not `this->`, and that is the whole of a bug this had:
            // the bubble has already been placed by the previous call, so a
            // rectangle measured in *its* space comes back with that placement
            // subtracted, and the next placement subtracts it again. It is
            // stable only while nothing has been placed yet - so the hover was
            // right and the drag was not, drifting a bubble-height per number
            // until the clamp caught it: measured at y 123 where the hover had
            // put the same cell's plate at y 470.
            const auto cap = host->getLocalArea (&anchor, anchor.getLocalBounds());

            // Centred on the caption, then pulled back inside the window. A
            // bubble that walks off the right-hand edge of the right-hand
            // column is a bubble nobody can read, and the clipping that would
            // otherwise have stopped it is exactly the clipping a child of
            // body_ does not have.
            int x = cap.getCentreX() - plateW_ / 2;
            int y = cap.getBottom() + kGap;
            x = juce::jlimit (kShade, juce::jmax (kShade, host->getWidth() - plateW_ - kShade), x);
            y = juce::jlimit (kShade, juce::jmax (kShade, host->getHeight() - kPlateH - kShade), y);

            setBounds (x - kShade, y - kShade, plateW_ + 2 * kShade, kPlateH + 2 * kShade);
            setVisible (true);
            toFront (false);
            return true;
        }

        // Takes down the reading `anchor` put up, and only that one.
        //
        // Two cells hand over on a single mouse move: the one being left reports
        // its exit before the one being entered reports its enter, both inside
        // the same event dispatch. An unconditional hide would take down the
        // bubble the second cell had just asked for, and the bubble would then
        // be missing on every move from one dial straight onto its neighbour.
        void hideFor (const juce::Component& anchor)
        {
            if (anchor_ != &anchor || ! mayShowFor (anchor))
                return;

            anchor_ = nullptr;
            setVisible (false);
        }

        // ---- one reading at a time ------------------------------------------
        //  A press outranks a hover, and only for the control it started on.
        //
        //  Without this, dragging a dial flickers between two readings: a
        //  RotaryVerticalDrag is vertical and a cell is 34px, so the pointer
        //  spends the drag wandering over the cell below - whose mouseEnter
        //  answers "the mouse is over me" and takes the bubble, until the drag's
        //  next event takes it back, several times a second. The hand is on one
        //  control and the number should follow the hand.
        void beginHold (const juce::Component& anchor) { hold_ = &anchor; }
        void endHold() { hold_ = nullptr; }

        void paint (juce::Graphics& g) override
        {
            // The plate is inset by kShade: neu's rim is drawn *outside* the
            // shape, so a plate filling the component would have its own shading
            // clipped off on every side and read as flat ink.
            const auto plate = getLocalBounds().toFloat().reduced ((float) kShade);

            neu::raised (g, plate, kCorner, findColour (plateColourId), kDepth);

            if (! neu::on())
            {
                // Flat has no rim to separate a floating box from the surface it
                // floats over, so it keeps the hairline the old readout box had.
                // Same corner as the fill, from the same rule, so the two cannot
                // disagree about the shape.
                g.setColour (findColour (edgeColourId).withAlpha (0.55f));
                g.drawRoundedRectangle (plate.reduced (0.5f),
                                        neu::corner (kCorner, plate.getHeight()), 1.0f);
            }

            auto r = plate.reduced ((float) kPadX, 0.0f).toNearestInt();

            // Two areas taken with jmin rather than by arithmetic on the
            // difference: the caption follows an enum on some cells ("FM 2" and
            // "SYNC" are the same dial), so the name can be wider or narrower
            // than the plate was last measured for, and a left/right split that
            // assumed otherwise would hand JUCE a negative rectangle.
            auto nameArea = r.removeFromLeft (juce::jmin (r.getWidth(), nameW_));
            r.removeFromLeft (juce::jmin (r.getWidth(), kGapText));

            g.setColour (findColour (nameColourId));
            g.setFont (labelFont (10.5f));
            g.drawText (name_, nameArea, juce::Justification::centredLeft, false);

            g.setColour ((juce::Colour) accent_);
            g.fillRoundedRectangle (plate.getX() + 4.0f, plate.getY() + 5.0f,
                                    2.5f, plate.getHeight() - 10.0f, 1.25f);
            g.setColour (findColour (valueColourId));
            //  The same advance measure() sized the plate with, so the number
            //  cannot outgrow the box it was measured into.
            osui::drawTabular (g, value_, r, valueFont (12.0f),
                               juce::Justification::centredRight);
        }

    private:
        // Whether this anchor is allowed the bubble at all: always, unless some
        // other control is holding it.
        bool mayShowFor (const juce::Component& anchor) const
        {
            return hold_ == nullptr || hold_ == &anchor;
        }

        void measure()
        {
            const int nameW  = (int) std::ceil (labelFont (10.5f).getStringWidthFloat (name_));
            //  At one advance per figure, which is what paint() draws it with.
            //  Measured proportionally, the plate grew when the number happened to
            //  contain wide digits - "0.111" is 3px narrower than "0.888" at 12pt -
            //  so a drag stepped the whole bubble wider on some values and not on
            //  others.
            const int valueW = (int) std::ceil (osui::tabularWidth (value_,
                                                                    valueFont (12.0f)));

            nameW_ = nameW;

            // Grows, never shrinks, for as long as the same control is showing.
            // A drag walks the number through "9.99" and "10.0" a hundred times
            // a second, and a plate that re-fitted on every one of those would
            // slide half the difference sideways each time it did - the number
            // would look like it was trembling rather than counting. The reset
            // is on the way in, in showFor: a new control measures from scratch.
            plateW_ = juce::jmax (plateW_,
                                  juce::jmax (kMinWidth,
                                              2 * kPadX + nameW + kGapText + valueW));
        }

        // Room for the rim, on all four sides. neu's `raised` spreads the
        // shading about 1.8px and offsets it another 1, so 4 is the first whole
        // number that cannot clip - and it is spent on both sides, which is why
        // the plate is 22 tall inside a 30px component.
        static constexpr int kShade = 4;
        // The plate's own corner, at the flat path's literal and as neu's
        // ceiling. neu resolves it against the shorter side (30% of 22 = 6.6),
        // so a skin's radius reaches it while a taller bubble does not turn into
        // a capsule - the same rule every other rounded thing here follows.
        static constexpr float kCorner = 6.0f;
        // Deeper than a card on purpose: this is the one shape in the editor
        // that is genuinely in front of everything else.
        static constexpr float kDepth = 1.6f;
        static constexpr int kPadX = 11;
        static constexpr int kGapText = 10;
        static constexpr int kGap = 1;        // plate top off the caption's floor
        static constexpr int kPlateH = 22;
        static constexpr int kMinWidth = 54;  // "VC  -1.00" is narrower than this

        const juce::Component* anchor_ = nullptr;   // whose reading is up
        const juce::Component* hold_ = nullptr;     // whose dial is being held
        ostheme::ThemeColour accent_;
        juce::String name_, value_;
        int nameW_ = 0;
        int plateW_ = kMinWidth;
    };

    // ------------------------------------------------------------------------
    //  How a cell finds the bubble that floats over its editor.
    //
    //  By walking up and looking for the type, not by asking a named child or a
    //  property: every container between a cell and body_ - the column, the
    //  page, the tabbed component - would otherwise have to know that a value
    //  bubble exists and pass it down, and the one that forgot would be the one
    //  whose dials silently had no readout.
    //
    //  Returns nullptr when there is none, which is the honest answer inside a
    //  test rig that built a cell with nothing above it.
    // ------------------------------------------------------------------------
    inline ValueBubble* findValueBubble (juce::Component& c)
    {
        for (auto* p = c.getParentComponent(); p != nullptr; p = p->getParentComponent())
            for (auto* child : p->getChildren())
                if (auto* b = dynamic_cast<ValueBubble*> (child))
                    return b;

        return nullptr;
    }
}
