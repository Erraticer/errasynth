#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <functional>

// ============================================================================
//  The zone's key range, as something you can take hold of.
//
//  The strip along the top of the keys used to be paintOverChildren: pixels with
//  no bounds, no hitTest and no drag state. Dragging its ends did nothing, and
//  not because the drag was mishandled - there was nothing there to drag. It
//  looked like a control and was a picture.
//
//  This is the control. It occupies the keyboard's own rectangle and sits above
//  it, and it takes the mouse only where it draws something: hitTest says yes for
//  the strip and the two end handles, no for everything else, so a press on a key
//  still reaches the key. One rectangle, two owners, settled per pixel.
//
//  The writer stays where it was. A drag here moves this component's own copy and
//  nothing else; the overlay is told on release, and the one call into the engine
//  is the same commitRow() the map's edge drags already use. Two gestures, one
//  write path - which is what keeps a range dragged here and a range dragged on
//  the map from being able to disagree about what a range is.
// ============================================================================
namespace osui::zonebar
{
    inline constexpr int kMidiMax = 127;      // MIDI's 128 keys, 0..127

    enum class KeyEdge { left, centre, right };

    // X of a key's own rectangle, in the keyboard's coordinates - which are this
    // component's too, since the two are given the same bounds.
    //
    // getRectangleForKey() is the rectangle JUCE draws that key in, so it already
    // carries the scroll offset, the scroll buttons' width and the black keys'
    // narrower rectangle. Re-deriving any of that here would be a second opinion
    // about where a key is, and the handle would part company with the key it is
    // supposed to be sitting on the first time a scroll happened.
    inline float keyX (const juce::MidiKeyboardComponent& keys, int note, KeyEdge edge)
    {
        if (keys.getWidth() <= 1)
            return -1.0f;

        // It asserts on a note outside the component's range.
        const auto key = keys.getRectangleForKey (juce::jlimit (0, kMidiMax, note));

        return edge == KeyEdge::left   ? key.getX()
             : edge == KeyEdge::centre ? key.getCentreX()
                                       : key.getRight();
    }

    // Where a mark may be drawn: the outermost keys are not on this list, because
    // the two scroll arrows are painted over them. Both conditions are the
    // component's own - getKeyStartPosition() past the width is exactly what JUCE
    // tests before it shows the right-hand arrow - so no width of an arrow is
    // written down here, it is asked for.
    inline juce::Range<float> drawArea (const juce::MidiKeyboardComponent& keys)
    {
        const float arrowW = (float) keys.getScrollButtonWidth();
        const bool  lowArrow  = keys.getLowestVisibleKey() > 0;
        const bool  highArrow = keys.getKeyStartPosition (kMidiMax) > (float) keys.getWidth();

        return { lowArrow  ? arrowW : 0.0f,
                 (float) keys.getWidth() - (highArrow ? arrowW : 0.0f) };
    }
}

namespace osui
{
    class ZoneRangeBar : public juce::Component
    {
    public:
        // Not const: getNoteAndVelocityAtPosition() and friends are not, and this
        // component only ever reads from it.
        explicit ZoneRangeBar (juce::MidiKeyboardComponent& keys) : keys_ (keys)
        {
            // true for this component, false for children there are none of: the
            // bar itself is hit-tested, and hitTest() below decides where.
            setInterceptsMouseClicks (true, false);

            // Set once for the whole component rather than per region, which works
            // because the mouse only ever reaches this component inside the strip
            // and the handles: a cursor that appears exactly where a drag is
            // possible is one that needs no explaining.
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        }

        // What to draw. Pushed by the overlay after every resync, so this class
        // never reads the engine and has no idea one exists.
        void setZone (int lowKey, int highKey, int root, bool multiZone = false)
        {
            if (lowKey == lowKey_ && highKey == highKey_ && root == root_ && multiZone == multiZone_)
                return;

            lowKey_ = lowKey;
            highKey_ = highKey;
            root_ = root;
            multiZone_ = multiZone;
            repaint();
        }

        void setZoneColour (juce::Colour c)
        {
            if (c == colour_)
                return;

            colour_ = c;
            repaint();
        }

        // A drag in progress: the new range, on every step. The overlay keeps its
        // own snapshot in step with this, so a resync landing mid-drag cannot
        // yank the range back to where it started.
        std::function<void (int lowKey, int highKey)> onDrag;

        // Released: this is the one moment a write is allowed, and the overlay
        // does it - see the note at the top about one write path.
        std::function<void (int lowKey, int highKey)> onCommit;

        // ------------------------------------------------------------------
        //  Hit testing. This is the whole reason the class exists.
        // ------------------------------------------------------------------
        bool hitTest (int x, int y) override
        {
            if (lookingThrough_) return false;
            const auto p = juce::Point<int> (x, y);

            return gripArea (lowKey_).contains (p)
                || gripArea (highKey_).contains (p)
                || stripArea().contains (p);
        }

        void paint (juce::Graphics& g) override
        {
            const auto area = zonebar::drawArea (keys_);

            const float l = juce::jmax (area.getStart(),
                                        zonebar::keyX (keys_, lowKey_, zonebar::KeyEdge::left));
            const float r = juce::jmin (area.getEnd(),
                                        zonebar::keyX (keys_, highKey_, zonebar::KeyEdge::right));

            if (r > l)
            {
                g.setColour (colour_.withAlpha (hover_ == Edge::whole ? 0.92f : 0.80f));
                g.fillRoundedRectangle ({ l, 0.0f, r - l, (float) kStripH }, 1.0f);
            }

            // The root mark, in the middle of its key. On the key's left edge it
            // read as the seam between two keys rather than a mark on one.
            const float rx = zonebar::keyX (keys_, root_, zonebar::KeyEdge::centre);

            if (rx >= area.getStart() && rx <= area.getEnd())
            {
                g.setColour (colour_);
                g.fillRect (rx - 1.0f, 0.0f, 2.0f, (float) getHeight());
            }

            paintGrip (g, lowKey_,  drag_ == Edge::low  || hover_ == Edge::low);
            paintGrip (g, highKey_, drag_ == Edge::high || hover_ == Edge::high);
        }

        //  Hover is the promise the cursor makes: the strip brightens when the
        //  whole range can be slid, and the grip under the pointer lights while
        //  its end can be resized - the grab is a drag with no other visible
        //  target, so a pointer-only answer leaves it looking like paint.
        void mouseMove (const juce::MouseEvent& e) override
        {
            if (drag_ != Edge::none)
                return;

            const auto p = e.getPosition();
            Edge h = Edge::none;

            if (gripArea (lowKey_).contains (p))        h = Edge::low;
            else if (gripArea (highKey_).contains (p))  h = Edge::high;
            else if (stripArea().contains (p))          h = Edge::whole;

            if (h != hover_)
            {
                hover_ = h;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hover_ != Edge::none)
            {
                hover_ = Edge::none;
                repaint();
            }
        }

        // ------------------------------------------------------------------
        //  Gestures
        // ------------------------------------------------------------------
        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();

            if (multiZone_ && lowKey_ == highKey_ && gripArea (lowKey_).contains (p))
                drag_ = Edge::both;
            else if (gripArea (lowKey_).contains (p))   drag_ = Edge::low;
            else if (gripArea (highKey_).contains (p))  drag_ = Edge::high;
            else if (stripArea().contains (p))          drag_ = Edge::whole;
            else                                        { drag_ = Edge::none; return; }

            // The two ends as they were when the drag started, not as they are
            // now: sliding the range has to be a move, and a move needs the place
            // it started from.
            startNote_ = noteAt (p);
            startLow_ = lowKey_;
            startHigh_ = highKey_;
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (drag_ == Edge::none)
                return;

            const int note = noteAt (e.getPosition());

            // Off the keys entirely (dragged below the band, or past an end that
            // has no key): keep the last range rather than guessing.
            if (note < 0)
                return;

            int lo = lowKey_;
            int hi = highKey_;

            switch (drag_)
            {
                case Edge::both:
                    // A one-key slice has one shared handle. Drag either way
                    // from the original key to extend just that side.
                    lo = juce::jmin (startLow_, note);
                    hi = juce::jmax (startHigh_, note);
                    break;

                case Edge::low:
                    // Never cross the high end, never invert: the engine clamps a
                    // crossed pair, and a clamp under the pointer is a drag that
                    // silently stops following.
                    lo = juce::jlimit (0, hi, note);
                    break;

                case Edge::high:
                    hi = juce::jlimit (lo, zonebar::kMidiMax, note);
                    break;

                case Edge::whole:
                {
                    // Slide, do not resize: the span is whatever it was when the
                    // press landed, and the pair stops against the keyboard's ends
                    // instead of one end overtaking the other.
                    const int span = startHigh_ - startLow_;
                    lo = juce::jlimit (0, zonebar::kMidiMax - span, startLow_ + (note - startNote_));
                    hi = lo + span;
                    break;
                }

                default:
                    return;
            }

            if (lo == lowKey_ && hi == highKey_)
                return;

            lowKey_ = lo;
            highKey_ = hi;
            repaint();

            if (onDrag != nullptr)
                onDrag (lo, hi);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (drag_ == Edge::none)
                return;

            drag_ = Edge::none;
            repaint();

            if (onCommit != nullptr)
                onCommit (lowKey_, highKey_);
        }

    private:
        enum class Edge { none, low, high, whole, both };

        static constexpr int kStripH     = 4;    // the strip the overlay used to draw
        static constexpr int kStripTouch = 8;    // ...and the slack that makes it hittable
        static constexpr int kGripW      = 16;   // a handle, not a hairline
        static constexpr int kGripH      = 22;   // what is drawn of it

        // A 16px handle can cover a whole key on the compact keyboard. Leave
        // the playable part of every white and black key clear in a kit.
        int gripHeight() const
        {
            return multiZone_ ? juce::jmin (kGripH, getHeight() / 4) : getHeight();
        }

        juce::Rectangle<int> gripArea (int note) const
        {
            const float cx = zonebar::keyX (keys_, note, zonebar::KeyEdge::centre);

            if (cx < 0.0f || cx > (float) getWidth())
                return {};

            return { juce::roundToInt (cx) - kGripW / 2, 0, kGripW, gripHeight() };
        }

        juce::Rectangle<int> stripArea() const
        {
            const auto area = zonebar::drawArea (keys_);

            const float l = juce::jmax (area.getStart(),
                                        zonebar::keyX (keys_, lowKey_, zonebar::KeyEdge::left));
            const float r = juce::jmin (area.getEnd(),
                                        zonebar::keyX (keys_, highKey_, zonebar::KeyEdge::right));

            if (r <= l)
                return {};

            return { juce::roundToInt (l), 0,
                     juce::jmax (1, juce::roundToInt (r - l)), juce::jmin (kStripH + kStripTouch, gripHeight()) };
        }

        void paintGrip (juce::Graphics& g, int note, bool active)
        {
            const auto box = gripArea (note);

            if (box.isEmpty())
                return;

            const float cx = (float) box.getCentreX();

            g.setColour (colour_.withAlpha (active ? 0.28f : 0.12f));
            g.fillRect (box);

            // A triangle pointing down into the keys, so the handle has an obvious
            // "here" - the band alone is a column of tint with no shape to it.
            juce::Path tri;
            tri.addTriangle (cx - 5.5f, 0.0f, cx + 5.5f, 0.0f, cx, (float) juce::jmin (box.getHeight(), kGripH));
            g.setColour (colour_);
            g.fillPath (tri);
        }

        int noteAt (juce::Point<int> p)
        {
            // JUCE checks the frontmost component before resolving the note.
            // Ignore our own handle only for this lookup during a range drag.
            const juce::ScopedValueSetter<bool> pass (lookingThrough_, true);
            return keys_.getNoteAndVelocityAtPosition (p.toFloat()).note;
        }

        juce::MidiKeyboardComponent& keys_;
        juce::Colour colour_ { 0xff185fa5 };

        int lowKey_  = 0;
        int highKey_ = zonebar::kMidiMax;
        int root_    = 60;
        bool multiZone_ = false, lookingThrough_ = false;

        Edge drag_  = Edge::none;
        Edge hover_ = Edge::none;
        int startNote_ = 0;
        int startLow_  = 0;
        int startHigh_ = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ZoneRangeBar)
    };
}
