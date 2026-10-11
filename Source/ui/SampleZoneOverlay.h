#pragma once
// ============================================================================
//  The sampler's zone map (M2b), drawn by us rather than hosted.
//
//  What it is
//  ----------
//  The SAMPLE page has a noise/sample layer with one waveform on it. This
//  overlay is what makes that one sample into an instrument: a table of zones,
//  each with its own key range and root, each pointing at its own audio. The
//  engine half landed in M1 (the zone pipeline) and M2a (the table's way in and
//  out - Sample::addZone and the six setters, Sample::setZoneEdit for a row
//  that is not selected, Sample::getBankVersion for "the table moved"). This is
//  the other half: something that shows the table and writes it.
//
//  Three bands, top to bottom - and why each one exists
//  ---------------------------------------------------
//    table   the numbers. Root / L-Key / H-Key / Gain / which row has audio.
//            Editing keys a semitone at a time is what a numeric strip is for;
//            the map below cannot resolve 3.75px per key.
//    map     the shape. 128 keys across, one block per zone, a root marker in
//            each block. What the table cannot show is where the gaps and the
//            overlaps are, and that is the one question a multisample answers.
//    keys    the root picker. Clicking a key sets the selected zone's root to
//            it, which is the one edit that is faster on a keyboard than in a
//            field.
//
//  What writes, and what does not
//  ------------------------------
//  Every write goes through the engine's own setters, one call each, never
//  through an edited copy of the table: the engine is the one that has to keep
//  the key map and the play windows consistent with the table
//  (docs/SAMPLER_ZONE_PLAN.md 3.14). During a drag only the local snapshot moves
//  - that is what keeps the block under the mouse - and the engine is told once,
//  on release. A second of dragging is therefore one republish of the bank, not
//  one per pixel, and the timer that watches for outside changes stands down
//  while the button is down so it cannot pull the table out from under the drag.
//
//  Deliberately absent, and where it went
//  --------------------------------------
//  Numeric entry boxes for every column, an auto-map button, a right-click
//  Split/Delete menu, and the list view that takes over past ~16 zones
//  (docs/SAMPLER_ZONE_PLAN.md 4.3 / 4.4) are M2c. The engine calls they would
//  need all exist; what is missing is the gesture design, and guessing it costs
//  more than leaving it out of the first pass.
//
//  Why no GL, unlike WavetableEditorOverlay
//  ----------------------------------------
//  That class hosts Vital's own WavetableEditSection, which needs a 3.2 core
//  context and a fork patch to open one. This is a juce::Component with a paint
//  method, so it needs neither - the same reason WavetableEditorPage.h could be
//  a plain header. The page and this overlay are the two ends of the same
//  decision: draw it ourselves.
// ============================================================================

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "ErraSynthTheme.h"
#include "ModDrag.h"
#include "NeuStyle.h"
// The band at the bottom is hosted rather than drawn, so this file needs the
// class it hosts - which is also the class the piano under the pages is. There
// is no cycle: NeuKeyboard.h knows about juce_audio_utils and NeuStyle.h and
// nothing about the sampler.
#include "NeuKeyboard.h"
// Visualisers.h brings the whole translation layer with it: zonesFromEngine /
// zoneEditToEngine (M2a), osui::kAccentOsc, and - through it - sample_source.h
// and ErraSynthAudioProcessor.h, so `vital::Sample` and `proc_.engine()` are
// both complete types here. One include, because that header already is the UI's
// single point of contact with the engine.
#include "Visualisers.h"

namespace osui
{
    class SampleZoneOverlay : public juce::Component,
                              private juce::Timer,
                              private juce::ChangeListener
    {
    public:
        explicit SampleZoneOverlay (ErraSynthAudioProcessor& proc)
            : proc_ (proc),
              keyboard_ (*proc.engine().getKeyboardState(),
                         juce::MidiKeyboardComponent::horizontalKeyboard)
        {
            jassert (proc.engine().getKeyboardState() != nullptr);

            // ------------------------------------------------------------------
            //  The keyboard band is a real keyboard, not a picture of one.
            //
            //  It used to be two loops over 128 keys drawn by paintKeys(), and
            //  the loops were an imitation of this file's own piano - black keys
            //  at 0.62 instead of 0.70 of a white, a 3px corner where the keys
            //  under the pages have none, a drawn edge where they have a gap,
            //  and a 7.5px note name against a 12px one. Measured against the
            //  editor's own keyboard (23px whites, 0.70 black ratio, labels at
            //  min(12, keyWidth * 0.9) - ErraSynthEditor.cpp:3517, NeuKeyboard.h)
            //  that is the whole difference between "a keyboard like ours" and
            //  "our keyboard", and it is not fixable by editing constants: 75
            //  whites in a 1081px band is 14.4px a key however it is shaded.
            //
            //  So the band hosts the same class the piano under the pages does,
            //  and everything that was being approximated comes from one place:
            //  the key width, the black-note proportions, the seam between two
            //  whites, the note name, the scroll arrows at both ends, and the
            //  colour every one of them is drawn in.
            //
            //  What it costs is the two gestures this band used to own. A click
            //  no longer drags the root along the keys and no longer sets the
            //  zone's range: the component takes the mouse, so a press picks a
            //  root through onKeyTap() and a drag is a glissando. The range is
            //  the map's job and always was - it is the band that can show where
            //  the gaps are, and the keyboard never could at 14.4px a key.
            // ------------------------------------------------------------------
            // The same six colours, section tag and key width the piano under
            // the pages gets - one call, so the two cannot drift.
            dressKeyboard (keyboard_);
            keyboard_.setLowestVisibleKey (36);          // C2, where most patches sit
            keyboard_.setScrollButtonsVisible (true);    // the < and > at each end
            keyboard_.onKeyTap = [this] (int note) { setRootFromKey (note); };

            // Escape, Delete, +, - and the up/down arrows are the overlay's, and
            // a focused MidiKeyboardComponent claims all of them for its
            // computer-keyboard mapping. This band is a root picker, not an
            // instrument you type on; the piano under the pages is still the
            // instrument you type on, and it keeps the focus it always had.
            keyboard_.setWantsKeyboardFocus (false);

            // The component scrolls itself, and the zone strip and the root mark
            // are drawn on top of it by this class - so a scroll has to repaint
            // them. Nothing else about it is a ChangeBroadcaster.
            keyboard_.addChangeListener (this);
            addAndMakeVisible (keyboard_);

            setWantsKeyboardFocus (true);

            resync (true);

            // Not a repaint timer: it is the "someone else moved the table"
            // watcher (a preset load, the sample page's own list, a second
            // overlay). 12Hz because a bank version is a cheap integer read and
            // the only thing a miss costs is that the picture is one frame
            // stale. It stands down while a drag is in flight - see
            // timerCallback.
            startTimerHz (12);
        }

        ~SampleZoneOverlay() override
        {
            keyboard_.removeChangeListener (this);
        }

        // The user asked to leave - Escape, or the close button. The editor owns
        // this object's lifetime, so it decides what "leave" means (and has to:
        // JUCE keeps using a component after one of its own event handlers
        // returns, so this class cannot destroy itself). Same contract as
        // WavetableEditorOverlay::onClose.
        std::function<void()> onClose;

        // ------------------------------------------------------------------
        //  Geometry. One place decides where the three bands are, and paint,
        //  hit testing and the published probe all read it - so a click cannot
        //  land in a band other than the one it was aimed at, which is the
        //  failure mode of a layout written three times.
        // ------------------------------------------------------------------
        juce::Rectangle<int> titleBand() const { return getLocalBounds().removeFromTop (kTitleH); }
        juce::Rectangle<int> bodyBand() const  { return getLocalBounds().withTrimmedTop (kTitleH); }

        juce::Rectangle<int> keysBand() const
        {
            auto b = bodyBand();
            return b.removeFromBottom (keysH());
        }

        juce::Rectangle<int> mapBand() const
        {
            auto b = bodyBand();
            b.removeFromBottom (keysH());
            return b.removeFromBottom (mapH());
        }

        juce::Rectangle<int> tableBand() const
        {
            auto b = bodyBand();
            b.removeFromBottom (keysH() + mapH());
            return b;
        }

        // The map scales with the window; the keyboard does not, because it is
        // now the same component the piano under the pages is and that one is
        // exactly osui::metrics::kKeyboardHeight tall (ErraSynthEditor.cpp:4161).
        // A band that was 92px in one window and 76 in another would be "a
        // keyboard like ours" again, which is the thing this replaced. Only the
        // label strip above it belongs to the overlay.
        int mapH() const  { return juce::jlimit (64, 170, bodyBand().getHeight() * 28 / 100); }
        int keysH() const { return kBandLabelH + osui::metrics::kKeyboardHeight; }

        // The map's drawing area, below its own little label strip. A key's x
        // is the only conversion the map and the keyboard share, so it lives
        // once (keyX) and both take their rectangle from it.
        juce::Rectangle<int> mapPlot() const
        {
            return mapBand().withTrimmedTop (kBandLabelH).reduced (kPad, 0);
        }

        juce::Rectangle<int> keysPlot() const
        {
            return keysBand().withTrimmedTop (kBandLabelH).reduced (kPad, 0);
        }

        // The title bar's three round buttons, right aligned. Published so the
        // probe and the hit test agree on where they are. The close button owns
        // the rightmost slot (the corner every window puts it in), which is why
        // + and - now sit one slot further left than they did before it existed.
        juce::Rectangle<int> closeRect() const
        {
            return titleBand().removeFromRight (kTitleH).reduced (3);
        }

        juce::Rectangle<int> plusRect() const
        {
            auto t = titleBand();
            t.removeFromRight (kTitleH);
            return t.removeFromRight (kTitleH).reduced (3);
        }

        juce::Rectangle<int> minusRect() const
        {
            auto t = titleBand();
            t.removeFromRight (kTitleH);
            t.removeFromRight (kTitleH);
            return t.removeFromRight (kTitleH).reduced (3);
        }

        // A zone's block on the map: low_key..high_key inclusive, as pixel
        // columns. Shared by paint and the map's hit test, so a block drawn at
        // one place is the block a click lands in.
        juce::Rectangle<float> zoneBlock (int i) const
        {
            const auto plot = mapPlot().toFloat();
            const auto& r = table_.rows[(size_t) i];
            const float x0 = keyX (plot, r.lowKey);
            const float x1 = keyX (plot, r.highKey + 1);
            return { x0, plot.getY(), juce::jmax (2.0f, x1 - x0), plot.getHeight() };
        }

        // ------------------------------------------------------------------
        //  Publishing. The project's own rule (tools/README.md): write a control,
        //  read the number back, and only then take the picture. This is the
        //  read-back for the overlay - one line, no screenshot needed, so "the
        //  table I built is not the table I got back" is visible from a log.
        // ------------------------------------------------------------------
        void publish (const char* what) const
        {
            if (! moddrag::traceEnabled())
                return;

            juce::String line ("zoneoverlay " + juce::String (what)
                               + "  zones=" + juce::String (table_.count())
                               + " sel=" + juce::String (table_.selected));

            if (auto* s = proc_.engine().getSample())
            {
                line += " bank=" + juce::String (s->getBankVersion());
                if (table_.selected >= 0 && table_.selected < table_.count())
                {
                    const auto& r = table_.rows[(size_t) table_.selected];
                    line += "  lo=" + juce::String (r.lowKey) + " hi=" + juce::String (r.highKey)
                          + " root=" + juce::String (r.root)
                          + " gain=" + juce::String (r.gain, 2)
                          + " audio=" + juce::String (r.hasSample ? 1 : 0);
                }
            }

            line += "  mapX=" + juce::String (mapPlot().getX())
                  + " mapW=" + juce::String (mapPlot().getWidth())
                  + " keysY=" + juce::String (keysPlot().getY())
                  + " keysW=" + juce::String (keysPlot().getWidth());

            moddrag::trace (line);
        }

        // Test hook, the same family as ERRA_SYNTH_WT_EDIT's mode byte. A
        // screenshot script can open this overlay (ERRA_SYNTH_ZONE_EDIT) but
        // cannot press the + button, so without this the best picture the
        // project can take is a one-zone table - which is the same as the
        // default and shows nothing.
        //
        // It spreads the keyboard evenly rather than reusing +'s "first gap"
        // placement, and the difference is the whole point: the default zone
        // covers all 128 keys, so every row + makes would land on top of it and
        // the map would be one colour. An even split is what makes the picture
        // mean something. The engine calls are the same ones the buttons make.
        void seedZones (int n)
        {
            auto* s = proc_.engine().getSample();
            if (s == nullptr)
                return;

            n = juce::jlimit (1, vital::Sample::kMaxZones, n);

            while (s->zoneCount() > 1)
                s->removeZone (s->zoneCount() - 1);

            while (s->zoneCount() < n)
            {
                const int before = s->zoneCount();
                addZone();
                if (s->zoneCount() == before)
                    break;          // the engine refused
            }

            const int have = s->zoneCount();
            for (int i = 0; i < have; ++i)
            {
                const int lo = (128 * i) / have;
                const int hi = (128 * (i + 1)) / have - 1;
                s->setZoneRange (i, lo, hi);
                s->setZoneRoot (i, juce::jlimit (0, kMidiMax, (lo + hi) / 2));
            }

            s->selectZone (0);
            resync (true);
            publish ("seed");
        }

        // ------------------------------------------------------------------
        //  paint
        // ------------------------------------------------------------------
        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

            const auto bounds = getLocalBounds().toFloat();

            // The overlay sits over the whole editor, so it has to read as a
            // sheet laid on top rather than as a page: one flat fill here (no
            // per-band panel colour) and the bands separated by hairlines, so
            // the eye groups the three rows without three boxing frames.
            g.setColour (kWidgetBg.darker (0.35f));
            g.fillRect (bounds);

            paintTitle (g);
            paintTable (g);
            paintMap (g);
            // No paintKeys(): the keyboard band is a child component now and
            // draws itself. Whatever this class still has to say about the table
            // is said in paintOverChildren - above the keys rather than instead
            // of them.
        }

        // The two marks the old hand-drawn keyboard carried that were about the
        // *table* rather than about the instrument: the selected zone's range as
        // a strip along the top of the keys, and its root as a bar. Everything
        // else that band used to draw - the keys, their colours, the seams
        // between them, the note names, the scroll arrows - belongs to
        // NeuKeyboard now, which draws it exactly as it draws the piano under
        // the pages.
        void paintOverChildren (juce::Graphics& g) override
        {
            if (table_.selected < 0 || table_.selected >= table_.count())
                return;

            const auto keys = keyboard_.getBounds();

            if (keys.getWidth() <= 1 || keys.getHeight() <= 1)
                return;

            const auto& r = table_.rows[(size_t) table_.selected];

            // The strip runs from the left edge of the low key to the right edge
            // of the high one. The right end used to be the left edge of the key
            // *after* the high one, which is the same x only while the top of the
            // range is a white key: a black key's rectangle sticks out about 6px
            // past where the next white key starts, so every zone topping out on
            // a sharp had 6px of its strip cropped.
            const auto x0 = keyXOnKeyboard (r.lowKey, KeyEdge::left);
            const auto x1 = keyXOnKeyboard (juce::jmax (r.lowKey, r.highKey), KeyEdge::right);

            // Clamped twice: to the keys at all (a zone running past the visible
            // octaves would otherwise draw its strip out of the band) and to the
            // keys the scroll arrows do not sit on.
            const auto area = keyDrawArea();
            const float left  = juce::jmax (area.getStart(), x0);
            const float right = juce::jmin (area.getEnd(), x1);

            if (right > left)
            {
                const float stripH = (float) juce::jlimit (3, 5, keys.getHeight() / 16);
                g.setColour (kAccentOsc.base.withAlpha (0.80f));
                g.fillRoundedRectangle ({ left, (float) keys.getY(), right - left, stripH }, 1.0f);
            }

            // The root mark goes in the middle of its key. On the left edge it
            // read as the seam between two keys rather than as a mark on one -
            // measured off a shot, the line sat at x=252 while the C-1 key it
            // belongs to runs 252..286 at that size.
            //
            // And it is drawn only when that middle is on screen and clear of the
            // arrows. Clamped to the edge of a scrolled band it would say the
            // leftmost key is the root, which is usually not true; leaving it out
            // says only that the root is elsewhere, which is. The strip above
            // still shows where the zone is, so nothing is left unsaid.
            const auto rx = keyXOnKeyboard (r.root, KeyEdge::centre);

            if (rx >= area.getStart() && rx <= area.getEnd())
            {
                g.setColour (kAccentOsc.base);
                g.fillRect (rx - 1.0f, (float) keys.getY(), 2.0f, (float) keys.getHeight());
            }
        }

        void resized() override
        {
            // The keyboard is the one child component - the rest of the bands
            // are painted - so this is where it gets its rectangle, and the
            // probe is re-published for the same reason it always was: a reading
            // taken at 1000px stops describing 1200px.
            keyboard_.setBounds (keysPlot());

            // The first layout is also the first moment the band has a width, so
            // it is the first moment "is the selected zone on screen" can be
            // answered at all - and the resync that ran in the constructor had
            // nothing to answer it with. Cheaper than a flag, and correct after
            // a window resize for the same reason.
            ensureZoneVisible (table_.selected);

            publish ("resized");
        }

        // ------------------------------------------------------------------
        //  Keyboard. Escape and Delete are the two gestures a mouse cannot
        //  express; the arrows move the selection, which is what makes the
        //  table navigable without aiming at a 16px row.
        // ------------------------------------------------------------------
        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::escapeKey)
            {
                if (onClose)
                    onClose();
                return true;
            }

            if (key.getKeyCode() == juce::KeyPress::deleteKey
                || key.getKeyCode() == juce::KeyPress::backspaceKey)
            {
                removeSelectedZone();
                return true;
            }

            const juce::juce_wchar c = key.getTextCharacter();
            if (c == '+' || c == '=')
            {
                addZone();
                return true;
            }
            if (c == '-' || c == '_')
            {
                removeSelectedZone();
                return true;
            }

            if (key.getKeyCode() == juce::KeyPress::upKey)
            {
                selectRow (table_.selected - 1);
                return true;
            }
            if (key.getKeyCode() == juce::KeyPress::downKey)
            {
                selectRow (table_.selected + 1);
                return true;
            }

            return false;
        }

        // ------------------------------------------------------------------
        //  Mouse
        // ------------------------------------------------------------------
        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();

            if (titleBand().contains (p))
            {
                // Close first, and note it is safe to call onClose from here:
                // the editor's handler is deferred through callAsync (see
                // openZoneOverlay), so this object is still alive when this
                // returns and JUCE can finish the click it started.
                if (closeRect().contains (p))      { if (onClose) onClose(); return; }
                if (plusRect().contains (p))       { addZone(); return; }
                if (minusRect().contains (p))      { removeSelectedZone(); return; }
                return;
            }

            if (tableBand().contains (p))
            {
                const int row = rowAt (p);
                if (row >= 0)
                    selectRow (row);
                return;
            }

            if (mapBand().contains (p))
            {
                grabFromMap (p);
                return;
            }

            // The keyboard band is deliberately absent here: it is a child
            // component and takes its own mouse. A press on it picks a root
            // through NeuKeyboard::onKeyTap -> setRootFromKey(), and sounds the
            // note on the way past, which is the one thing a keyboard beats a
            // numeric field at.
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging_ || grabZone_ < 0 || grabZone_ >= table_.count())
                return;

            const auto p = e.getPosition();

            switch (grab_)
            {
                case Grab::lowEdge:
                {
                    auto& r = rowRef (grabZone_);
                    const int k = keyAt (mapPlot(), p.x);
                    // Never cross the high edge, and never invert: a zone whose
                    // low is above its high has no key map entry that is not a
                    // surprise, and the engine would have to invent a rule for
                    // it (it clamps, which would silently undo the drag).
                    r.lowKey = juce::jlimit (0, r.highKey, k);
                    repaint();
                    break;
                }
                case Grab::highEdge:
                {
                    auto& r = rowRef (grabZone_);
                    const int k = keyAt (mapPlot(), p.x);
                    r.highKey = juce::jlimit (r.lowKey, kMidiMax, k);
                    repaint();
                    break;
                }
                case Grab::rootInMap:
                    applyRootAt (p);
                    break;
                default:
                    break;
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (! dragging_)
                return;

            // One write, on release. Everything the drag drew was the local
            // snapshot; this is the only moment the engine and the picture are
            // allowed to be the same thing, and resync is the read that proves
            // it (the probe line carries the engine's own bank version).
            //
            // The grab kind has to be read *before* the state is cleared - it is
            // what says which of the two writes this was.
            const int z = grabZone_;
            const Grab kind = grab_;

            dragging_ = false;
            grab_ = Grab::none;
            grabZone_ = -1;

            if (z < 0 || z >= table_.count())
                return;

            commitRow (z, kind);
        }

        // The cursor is the cheapest possible documentation of the map's three
        // gestures, and the only one that needs no text: resize at an edge, a
        // crosshair where a root can be dragged.
        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();
            CursorKind want = CursorKind::normal;

            // Only the map's three gestures need a cursor. The keyboard band is
            // a child component and sets its own - and it is the one band whose
            // cursor is already right, because a keyboard has been a keyboard
            // everywhere else for a century.
            if (mapBand().contains (p))
            {
                const auto hit = hitZoneAt (p);
                if (hit.zone >= 0)
                    want = hit.edge ? CursorKind::resize : CursorKind::cross;
            }

            if (want != cursor_)
            {
                cursor_ = want;
                setMouseCursor (want == CursorKind::resize
                                    ? juce::MouseCursor::LeftRightResizeCursor
                                    : want == CursorKind::cross
                                          ? juce::MouseCursor::CrosshairCursor
                                          : juce::MouseCursor::NormalCursor);
            }
        }

    private:
        // ------------------------------------------------------------------
        //  Constants
        // ------------------------------------------------------------------
        static constexpr int kTitleH    = 26;
        static constexpr int kBandLabelH = 15;
        static constexpr int kPad       = 6;
        static constexpr int kRowH      = 17;
        static constexpr int kHeadH     = 16;
        static constexpr int kMidiMax   = 127;
        static constexpr float kEdgePx  = 7.0f;   // how close to an edge counts as it

        struct RowGrab
        {
            int zone = -1;      // which row the drag is on
            bool edge = false;  // true: an edge (range), false: the middle (root)
        };

        // Two grabs, not three: the keyboard band is a hosted component and
        // cannot be dragged any more, so the only root drag is the map's.
        enum class Grab { none, lowEdge, highEdge, rootInMap };
        enum class CursorKind { normal, resize, cross };

        // ------------------------------------------------------------------
        //  Model
        // ------------------------------------------------------------------
        void resync (bool force)
        {
            auto* s = proc_.engine().getSample();
            if (s == nullptr)
            {
                if (! table_.empty())
                {
                    table_ = {};
                    bankVersion_ = -1;
                    repaint();
                }
                return;
            }

            const int bv = s->getBankVersion();
            const int sel = s->selectedZone();

            if (! force && bv == bankVersion_ && sel == table_.selected)
                return;

            const int wasSelected = table_.selected;

            bankVersion_ = bv;
            table_ = zonesFromEngine (s);

            // A removal can leave the selection past the end - the engine clamps
            // its own copy, and this is the picture agreeing with it rather than
            // keeping a stale index alive one frame too long.
            if (! table_.empty())
                table_.selected = juce::jlimit (0, table_.count() - 1, table_.selected);

            // The selection also moves from outside this class - a preset load,
            // the sample page's own list, the + button - and the band has to
            // follow that exactly as it follows a click on a row. On a *change*
            // only, though: scrolling on every sync would mean the user could
            // never leave the selected zone's octaves at all, because the 12Hz
            // watcher would put them back four times a second.
            if (table_.selected != wasSelected)
                ensureZoneVisible (table_.selected);

            repaint();
            publish ("sync");
        }

        void timerCallback() override
        {
            // A drag is a write in progress. Resyncing here would rebuild the
            // table from the engine - which does not know about the drag yet -
            // and the block would jump back to where it started under the mouse.
            if (dragging_)
                return;

            resync (false);
        }

        void selectRow (int index)
        {
            if (index < 0 || index >= table_.count())
                return;

            if (auto* s = proc_.engine().getSample())
                s->selectZone (index);

            table_.selected = index;
            // The band is a window on 128 keys, so a row whose zone is off the
            // visible octaves has to bring it back - otherwise selecting row 4
            // in the table leaves a keyboard showing row 1's root and no sign of
            // why.
            ensureZoneVisible (index);
            repaint();
            publish ("select");
        }

        void addZone()
        {
            auto* s = proc_.engine().getSample();
            if (s == nullptr || s->zoneCount() >= vital::Sample::kMaxZones)
                return;

            // Where the new row goes. M2a deliberately kept addZone explicit -
            // it does not carve a neighbour up - so the placement is the
            // caller's choice, and the useful one is the first *uncovered* run
            // of keys: a row you can hear on its own without moving something
            // else first. The default single zone covers all 128, so on a fresh
            // table there is no such run and the row lands on the full width,
            // where it overlaps rather than hides.
            int lo = 0, hi = kMidiMax;
            freeRange (12, lo, hi);

            vital::Sample::Zone z;
            z.name     = "Zone " + std::to_string (s->zoneCount() + 1);
            z.low_key  = lo;
            z.high_key = hi;
            z.root     = (lo + hi) / 2;
            z.gain     = 1.0f;

            const int idx = s->addZone (z);
            s->selectZone (idx);

            resync (true);
            publish ("add");
        }

        // The first span of `want` keys nothing covers, or the whole width when
        // nothing is free. Read off the picture's own snapshot rather than the
        // engine's key map, because the snapshot is what the user is looking at
        // and a new row has to land where the table says the gap is.
        void freeRange (int want, int& lo, int& hi) const
        {
            bool used[128] = { false };
            for (int i = 0; i < table_.count(); ++i)
            {
                const auto& r = table_.rows[(size_t) i];
                for (int k = juce::jmax (0, r.lowKey); k <= juce::jmin (kMidiMax, r.highKey); ++k)
                    used[k] = true;
            }

            for (int k = 0; k + want <= 128; )
            {
                if (used[k])
                {
                    ++k;
                    continue;
                }

                int j = k;
                while (j < 128 && ! used[j])
                    ++j;

                if (j - k >= want)
                {
                    lo = k;
                    hi = k + want - 1;
                    return;
                }

                k = j;
            }

            lo = 0;
            hi = kMidiMax;
        }

        void removeSelectedZone()
        {
            auto* s = proc_.engine().getSample();
            if (s == nullptr)
                return;

            // One zone is the default and is what every existing preset has;
            // removing it would leave a sampler with no row and the sample page
            // with nothing to show, so the floor is one rather than zero.
            if (s->zoneCount() <= 1)
            {
                publish ("remove-refused");
                return;
            }

            s->removeZone (s->selectedZone());
            resync (true);
            publish ("remove");
        }

        // The one write a drag can owe. A range drag never moves the root and a
        // root drag never moves the range, so the kind picks the setter rather
        // than both being called - a second setter would republish the bank for
        // a field nobody touched.
        void commitRow (int z, Grab kind)
        {
            auto* s = proc_.engine().getSample();
            if (s == nullptr || z < 0 || z >= table_.count())
                return;

            const auto& r = table_.rows[(size_t) z];

            if (kind == Grab::lowEdge || kind == Grab::highEdge)
                s->setZoneRange (z, r.lowKey, r.highKey);
            else if (kind == Grab::rootInMap)
                s->setZoneRoot (z, r.root);
            else
                return;

            resync (true);
            publish ("commit");
        }

        // The root, dragged on the map. The keyboard's own root gesture is
        // setRootFromKey(), below - it writes straight to the engine instead,
        // because a press is not a drag and there is no snapshot to keep.
        void applyRootAt (juce::Point<int> p)
        {
            if (grabZone_ < 0 || grabZone_ >= table_.count())
                return;

            const auto plot = mapPlot();
            auto& r = rowRef (grabZone_);
            r.root = keyAt (plot, p.x);
            repaint();
        }

        // ------------------------------------------------------------------
        //  The keyboard band's one gesture
        // ------------------------------------------------------------------
        //  A key was pressed on the band's keyboard. That sets the selected
        //  zone's root - the edit a keyboard beats a field at, and the whole
        //  reason that band is worth 76px of the window.
        //
        //  The press also sounds the note: NeuKeyboard goes through the engine's
        //  own keyboard state, so the piano under the pages lights up with it.
        //  "Make this the root" and "let me hear it" are the same gesture here,
        //  which is what a root picker for a sampler should be.
        void setRootFromKey (int note)
        {
            auto* s = proc_.engine().getSample();
            if (s == nullptr || table_.selected < 0 || table_.selected >= table_.count())
                return;

            note = juce::jlimit (0, kMidiMax, note);

            if (table_.rows[(size_t) table_.selected].root == note)
                return;                 // a glissando that comes back to where it started

            s->setZoneRoot (table_.selected, note);
            resync (true);
            publish ("root-keys");
        }

        // Where a note sits inside the keyboard component, in overlay
        // coordinates.
        //
        // Which part of a key's rectangle a caller is asking for. A range starts
        // at a key's left edge and ends at another's right edge; a root mark goes
        // in the middle of its own key.
        enum class KeyEdge { left, centre, right };

        // getRectangleForKey() is the rectangle JUCE itself draws the key into,
        // in the component's own coordinates - so it already carries the scroll
        // offset, the two scroll buttons' width and the difference between a
        // black key's rectangle and the white one it stands on. Re-deriving any
        // of that here would be a second opinion about where a key is, and the
        // strip and the key would part company the first time a scroll happened.
        float keyXOnKeyboard (int note, KeyEdge edge = KeyEdge::left) const
        {
            if (keyboard_.getWidth() <= 1)
                return -1.0f;

            // It asserts on a note outside the component's range.
            const auto key = keyboard_.getRectangleForKey (juce::jlimit (0, kMidiMax, note));

            const float x = edge == KeyEdge::left    ? key.getX()
                          : edge == KeyEdge::centre  ? key.getCentreX()
                                                     : key.getRight();

            return (float) keyboard_.getX() + x;
        }

        // Where a mark may be drawn: the keys the two scroll arrows are painted
        // over are not on this list. Both conditions are the component's own -
        // the arrows sit on the outermost keys whenever the keyboard is scrolled,
        // and getKeyStartPosition() past the width is exactly what JUCE tests
        // before showing the right-hand one.
        juce::Range<float> keyDrawArea() const
        {
            const float arrowW = (float) keyboard_.getScrollButtonWidth();
            const bool  lowArrow  = keyboard_.getLowestVisibleKey() > 0;
            const bool  highArrow = keyboard_.getKeyStartPosition (kMidiMax)
                                      > (float) keyboard_.getWidth();

            const float x = (float) keyboard_.getX();
            const float w = (float) keyboard_.getWidth();

            return { x + (lowArrow  ? arrowW : 0.0f),
                     x + w - (highArrow ? arrowW : 0.0f) };
        }

        // The component scrolls itself and the strip and the root mark are drawn
        // over it, so a scroll has to repaint them.
        void changeListenerCallback (juce::ChangeBroadcaster*) override
        {
            repaint();
        }

        // Bring a zone's range into the octaves the keyboard is showing. Called
        // when the selection moves: the band is about 47 whites wide out of 75,
        // so without this a row selected in the table can be a zone whose root
        // nobody can see - and the band reads as broken rather than as scrolled.
        void ensureZoneVisible (int index)
        {
            if (index < 0 || index >= table_.count())
                return;

            const auto keys = keyboard_.getBounds();

            if (keys.getWidth() <= 1)
                return;

            const auto& r = table_.rows[(size_t) index];
            const auto x0 = keyXOnKeyboard (r.lowKey);
            const auto x1 = keyXOnKeyboard (juce::jmin (kMidiMax, r.highKey + 1));

            // Both edges, not just the low one: a zone whose low key is on
            // screen and whose high key is not is a zone you are being shown the
            // wrong half of.
            if (x0 >= (float) keys.getX() && x1 <= (float) keys.getRight())
                return;

            // How much fits, in semitones. From the components' own numbers
            // rather than a constant, so a change of key width does not leave
            // this scrolling to a distance it made up.
            const float usable = (float) keys.getWidth()
                               - 2.0f * (float) juce::jmin (keyboard_.getScrollButtonWidth(),
                                                            keys.getWidth() / 2);
            const int whites = juce::jmax (1, (int) (usable / juce::jmax (1.0f, keyboard_.getKeyWidth())));
            const int semis = juce::jmax (6, whites * 12 / 7);

            // A zone wider than the window cannot be centred into it, and
            // pretending otherwise lands the scroll in the middle of a range
            // with no edge in sight. Anchoring its low end is the useful answer:
            // the root mark is somewhere inside the range and that is what you
            // came to look at.
            const int first = (r.highKey - r.lowKey) >= semis
                                ? r.lowKey - 1
                                : (r.lowKey + r.highKey) / 2 - semis / 2;

            keyboard_.setLowestVisibleKey (juce::jlimit (0, kMidiMax, first));
        }

        // ------------------------------------------------------------------
        //  Geometry helpers
        // ------------------------------------------------------------------
        // isBlackKey() used to live here, for the keyboard this file drew. The
        // band is a hosted MidiKeyboardComponent now and the component knows
        // which of its keys are black, so a second copy of that answer - one
        // that could disagree with the drawn keys at the seam - is gone.

        // This used to be a hand-rolled noteName() plus key / 12 - 1, which was
        // one octave off what the keys themselves say: JUCE spells the octave as
        // note / 12 + (octaveNumForMiddleC - 5), and the keyboard's default of 3
        // makes that note / 12 - 2. So the same key was "C-1" in the table and
        // "C-2" on the key wearing the same name two inches below it.
        //
        // Deriving it a second time is what let them drift, so now the table asks
        // the component. Reading getOctaveForMiddleC() rather than a copied 3
        // means that if anyone ever re-tunes the keyboard's octave, the column
        // above it moves with it instead of silently disagreeing again.
        juce::String noteLabel (int key) const
        {
            return juce::MidiMessage::getMidiNoteName (key, true, true,
                                                       keyboard_.getOctaveForMiddleC());
        }

        static float keyX (juce::Rectangle<float> plot, int key)
        {
            return plot.getX() + plot.getWidth() * (float) key / (float) (kMidiMax + 1);
        }

        static int keyAt (juce::Rectangle<int> plot, int x)
        {
            if (plot.getWidth() <= 0)
                return 0;
            const float t = (float) (x - plot.getX()) / (float) plot.getWidth();
            return juce::jlimit (0, kMidiMax, (int) std::floor (t * (float) (kMidiMax + 1)));
        }

        int rowAt (juce::Point<int> p) const
        {
            const auto band = tableBand();
            const int y = p.y - band.getY() - kHeadH;
            if (y < 0)
                return -1;
            const int row = y / kRowH;
            return row < table_.count() ? row : -1;
        }

        // Which zone's block is under p, and whether p is on one of its edges
        // (the range gestures) rather than its middle (the root gesture).
        RowGrab hitZoneAt (juce::Point<int> p) const
        {
            RowGrab out;
            for (int i = table_.count() - 1; i >= 0; --i)   // later zones draw on top
            {
                const auto b = zoneBlock (i);
                if (! b.contains ((float) p.x, (float) p.y))
                    continue;

                out.zone = i;
                const float left = std::fabs ((float) p.x - b.getX());
                const float right = std::fabs ((float) p.x - b.getRight());
                out.edge = juce::jmin (left, right) <= kEdgePx;
                // Which edge is decided by the drag itself (lowEdge/highEdge are
                // only chosen for a real drag attempt), so a hit that is on an
                // edge reports the side; a plain contains() is not enough to say
                // which one, and guessing here would fight the drag.
                return out;
            }
            return out;
        }

        void grabFromMap (juce::Point<int> p)
        {
            const auto hit = hitZoneAt (p);
            if (hit.zone < 0)
                return;

            selectRow (hit.zone);

            if (hit.zone >= 0 && hit.zone < table_.count())
            {
                const auto b = zoneBlock (hit.zone);
                const float left = std::fabs ((float) p.x - b.getX());
                const float right = std::fabs ((float) p.x - b.getRight());

                if (left <= kEdgePx && left <= right)       grab_ = Grab::lowEdge;
                else if (right <= kEdgePx)                  grab_ = Grab::highEdge;
                else                                        grab_ = Grab::rootInMap;
            }

            grabZone_ = hit.zone;
            dragging_ = true;
        }

        sampleedit::ZoneRow& rowRef (int i) { return table_.rows[(size_t) i]; }

        // ------------------------------------------------------------------
        //  Band painters
        // ------------------------------------------------------------------
        void paintTitle (juce::Graphics& g)
        {
            const auto band = titleBand();

            // The sheet's own header, in the shape a panel header has: a
            // heading plate, the module lamp, the name in the same bold the
            // pages use for their module titles, and a hairline under it. This
            // is the one band that is not a panel, so it gets no rounded plate.
            g.setColour (kHeadingBg.withAlpha (0.85f));
            g.fillRect (band);

            const float d = 8.0f;
            const juce::Rectangle<float> lamp ((float) band.getX() + kPad + 1.0f,
                                               (float) band.getCentreY() - d * 0.5f, d, d);
            g.setColour (kAccentOsc.base);
            g.fillEllipse (lamp);

            g.setColour (kHeadingText);
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawText ("ZONE MAP", band.withTrimmedLeft (kPad + 17),
                        juce::Justification::centredLeft, false);

            g.setColour (kBodyText.withAlpha (0.5f));
            g.setFont (labelFont (10.0f));
            g.drawText (juce::String (table_.count()) + (table_.count() == 1 ? " zone" : " zones")
                            + "   ESC / x closes",
                        band.withTrimmedRight (kTitleH * 3), juce::Justification::centred, false);

            paintRoundButton (g, closeRect(), "x", true);
            paintRoundButton (g, plusRect(), "+", table_.count() < vital::Sample::kMaxZones);
            paintRoundButton (g, minusRect(), "-", table_.count() > 1);

            g.setColour (kBorder.withAlpha (0.55f));
            g.fillRect (band.getX(), band.getBottom() - 1, band.getWidth(), 1);
        }

        void paintRoundButton (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& glyph,
                               bool enabled)
        {
            const auto rf = r.toFloat();

            // A disc, because that is what a button is everywhere else in this
            // UI - the panel switchers, the dock lamps, the sample page's own
            // round controls. The flat branch keeps the old rounded square, so a
            // skin that does not ask for neu draws exactly what it drew before.
            if (neu::on())
            {
                neu::raisedDisc (g, rf, kWidgetBg);
            }
            else
            {
                g.setColour (kWidgetBg);
                g.fillEllipse (rf);
                g.setColour (kBorder.withAlpha (0.6f));
                g.drawEllipse (rf, 1.0f);
            }

            g.setColour (kAccentOsc.base.withAlpha (enabled ? 0.55f : 0.18f));
            g.drawEllipse (rf.reduced (0.5f), 1.0f);

            g.setColour (enabled ? kHeadingText : kOffText);
            g.setFont (labelFont (13.0f));
            g.drawText (glyph, r, juce::Justification::centred, false);
        }

        // The plate a band is drawn on. Same two branches ParamPanel::paint has
        // (ParamPanel.h:457-525), for the same reason: the neumorphic look is
        // the skin's decision, and a skin that does not ask for it has to get
        // exactly the old drawing - a rounded fill and a hairline border.
        void paintPlate (juce::Graphics& g, juce::Rectangle<int> band)
        {
            const auto r = band.toFloat().reduced (0.5f);

            if (neu::on())
            {
                neu::raised (g, r, 6.0f, kWidgetBg);
                return;
            }

            g.setColour (kWidgetBg);
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (kBorder.withAlpha (0.5f));
            g.drawRoundedRectangle (r, 6.0f, 1.0f);
        }

        // A plate plus its name plate: the lamp, the title in the same bold the
        // module panels use, and the hint at the right end. Every band of this
        // overlay is grouped through here, so the bands cannot drift into two
        // different ideas of what a heading looks like.
        void paintPanel (juce::Graphics& g, juce::Rectangle<int> band,
                         const juce::String& title, const juce::String& hint)
        {
            paintPlate (g, band);

            auto strip = band.removeFromTop (kBandLabelH);

            // Only the top two corners are rounded: the strip is the plate's own
            // top edge, not a bar resting on it.
            juce::Path top;
            top.addRoundedRectangle ((float) strip.getX(), (float) strip.getY(),
                                     (float) strip.getWidth(), (float) strip.getHeight(),
                                     6.0f, 6.0f, true, true, false, false);
            g.setColour (kHeadingBg.withAlpha (0.85f));
            g.fillPath (top);

            const float d = 7.0f;
            const juce::Rectangle<float> lamp ((float) strip.getX() + kPad + 1.0f,
                                               (float) strip.getCentreY() - d * 0.5f, d, d);
            g.setColour (kAccentOsc.base);
            g.fillEllipse (lamp);

            g.setColour (kHeadingText);
            g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
            g.drawText (title, strip.withTrimmedLeft (kPad + 14),
                        juce::Justification::centredLeft, false);

            if (hint.isNotEmpty())
            {
                g.setColour (kBodyText.withAlpha (0.5f));
                g.setFont (labelFont (9.5f));
                g.drawText (hint, strip.withTrimmedRight (kPad),
                            juce::Justification::centredRight, false);
            }
        }

        void paintTable (juce::Graphics& g)
        {
            auto band = tableBand();          // removeFromTop mutates it: not const
            if (band.getHeight() <= kHeadH)
                return;

            // The list is a plate like every other grouping in this UI, rather
            // than a table floated on the sheet. Its header row is the name
            // plate, so the plate costs no height the rows did not already have.
            paintPlate (g, band.withTrimmedBottom (kPad / 2));

            const auto cols = tableColumns (band);

            // Header
            auto head = band.removeFromTop (kHeadH);
            g.setColour (kHeadingBg.withAlpha (0.45f));
            g.fillRect (head);
            g.setColour (kBodyText.withAlpha (0.55f));
            g.setFont (labelFont (9.5f));
            drawCell (g, head, cols[0], "NAME");
            drawCell (g, head, cols[1], "ROOT");
            drawCell (g, head, cols[2], "L-KEY");
            drawCell (g, head, cols[3], "H-KEY");
            drawCell (g, head, cols[4], "GAIN");
            drawCell (g, head, cols[5], "AUDIO");

            g.setColour (kBorder.withAlpha (0.45f));
            g.fillRect (band.getX(), head.getBottom(), band.getWidth(), 1);

            for (int i = 0; i < table_.count(); ++i)
            {
                auto row = juce::Rectangle<int> (band.getX(), band.getY() + i * kRowH,
                                                 band.getWidth(), kRowH);
                if (row.getBottom() > band.getBottom())
                    break;

                const bool sel = (i == table_.selected);
                const auto& r = table_.rows[(size_t) i];

                if (sel)
                {
                    // A wash and a rail, not a bar of colour. An accent at 0.22
                    // across a whole row was the loudest thing on the sheet, and
                    // the row still has to read as one of sixteen.
                    const auto hl = row.toFloat().reduced (2.0f, 1.0f);
                    g.setColour (kAccentOsc.base.withAlpha (0.16f));
                    g.fillRoundedRectangle (hl, 4.0f);
                    g.setColour (kAccentOsc.base);
                    g.fillRoundedRectangle (hl.withWidth (3.0f), 1.5f);
                }
                else if (i % 2 == 1)
                {
                    g.setColour (kWidgetBg.withAlpha (0.25f));
                    g.fillRect (row);
                }

                const auto textCol = sel ? kHeadingText : kBodyText.withAlpha (0.9f);

                // The row's own colour swatch, so the table and the map are
                // obviously the same seven zones and not two lists.
                auto swatch = row.removeFromLeft (10).reduced (2, 5);
                g.setColour (zoneColour (i));
                g.fillRoundedRectangle (swatch.toFloat(), 2.0f);

                g.setColour (textCol);
                g.setFont (labelFont (10.5f));

                drawCell (g, row, cols[0], r.name.isEmpty() ? "-" : r.name);
                drawCell (g, row, cols[1], noteLabel (r.root));
                drawCell (g, row, cols[2], noteLabel (r.lowKey));
                drawCell (g, row, cols[3], noteLabel (r.highKey));
                drawCell (g, row, cols[4], juce::String (r.gain, 1) + " dB");

                g.setColour (r.hasSample ? textCol : kBodyText.withAlpha (0.35f));
                drawCell (g, row, cols[5], r.hasSample
                                            ? juce::String (r.pcmLength) + " @ "
                                                  + juce::String (r.pcmRate / 1000.0, 1) + "k"
                                            : juce::String ("no audio"));
            }
        }

        void paintMap (juce::Graphics& g)
        {
            const auto band = mapBand();
            const auto plot = mapPlot();

            // The map and the keyboard below it are one panel, not two: they are
            // the same 128 columns drawn twice, and two boxes would say they are
            // two different things. The plate spans both bands; the keyboard
            // band simply draws no second header.
            paintPanel (g, bodyBand().withTop (band.getY()).withTrimmedTop (kPad / 2),
                        "KEY MAP",
                        // The separator has to be decoded: juce::String's
                        // `const char*` constructor reads one byte to one
                        // codepoint, so a raw U+00B7 arrives on screen as two
                        // characters. tools/scan_utf8_literals.py.
                        juce::String::fromUTF8 ("drag an edge for the range, its middle for root  \xC2\xB7  "
                                                "click a key to set it"));

            const auto pf = plot.toFloat();

            // The plot's well, so an empty map still reads as "a map with
            // nothing in it" rather than as blank space. A groove cut into the
            // plate - the same thing a knob's well is.
            if (neu::on())
            {
                neu::inset (g, pf, 4.0f, kWidgetBg.darker (0.10f));
            }
            else
            {
                g.setColour (kWidgetBg.darker (0.10f));
                g.fillRoundedRectangle (pf, 4.0f);
                g.setColour (kBorder.withAlpha (0.35f));
                g.drawRoundedRectangle (pf, 4.0f, 1.0f);
            }

            // Octave lines: C of every octave, plus a brighter one at middle C
            // (60), which is kMidiTrackCenter and the engine's default root.
            for (int key = 0; key <= kMidiMax; key += 12)
            {
                const float x = keyX (plot.toFloat(), key);
                g.setColour (kBodyText.withAlpha (key == 60 ? 0.30f : 0.13f));
                g.fillRect (x, (float) plot.getY(), 1.0f, (float) plot.getHeight());
            }

            for (int i = 0; i < table_.count(); ++i)
            {
                const auto b = zoneBlock (i);
                const bool sel = (i == table_.selected);
                const juce::Colour col = zoneColour (i);

                // A block is a key range, not a bar: the fill stays a wash and
                // the colour lives in the outline, which is how every other
                // accent in this UI is spent. The selected block is the one
                // exception, and only by one step of alpha plus a thicker line.
                // Inset horizontally so two zones that share a boundary read as
                // two blocks rather than as one field of colour - the hit test
                // still uses the full `b`, so what a click lands in is unchanged.
                const auto bd = b.reduced (1.5f, 0.0f);
                g.setColour (col.withAlpha (sel ? 0.26f : 0.14f));
                g.fillRoundedRectangle (bd, 5.0f);

                g.setColour (sel ? col : col.withAlpha (0.55f));
                g.drawRoundedRectangle (bd.reduced (0.5f), 5.0f, sel ? 1.6f : 1.0f);

                // The root marker: a triangle sitting on the block's floor at the
                // root's x, which is the one piece of the map's information that
                // has no other home (the number is in the table; its *place* is
                // here).
                const float rx = keyX (plot.toFloat(), table_.rows[(size_t) i].root);
                juce::Path tri;
                const float top = b.getBottom() - 12.0f;
                tri.addTriangle (rx, top, rx - 4.5f, b.getBottom() - 2.0f,
                                 rx + 4.5f, b.getBottom() - 2.0f);
                g.setColour (sel ? col : col.withAlpha (0.75f));
                g.fillPath (tri);

                if (b.getWidth() > 46.0f)
                {
                    g.setColour (sel ? kHeadingText : kBodyText.withAlpha (0.7f));
                    g.setFont (labelFont (9.5f));
                    g.drawText (table_.rows[(size_t) i].name.isEmpty()
                                    ? juce::String ("Z") + juce::String (i + 1)
                                    : table_.rows[(size_t) i].name,
                                b.reduced (4.0f, 2.0f).withTrimmedBottom (12.0f),
                                juce::Justification::centred, false);
                }
            }

        }

        // The columns, in one place, left to right. Built by peeling off the
        // right edge, which is why the indices look reversed here: whatever is
        // peeled first ends up furthest right, so the last one peeled (AUDIO)
        // would land on the left. Peeling in the reverse of the order they are
        // read is what keeps NAME / ROOT / L-KEY / H-KEY / GAIN / AUDIO.
        static std::array<juce::Rectangle<int>, 6> tableColumns (juce::Rectangle<int> band)
        {
            auto r = band.reduced (kPad, 0);
            std::array<juce::Rectangle<int>, 6> c {};

            c[5] = r.removeFromRight (juce::jmax (78, r.getWidth() / 4));   // AUDIO
            c[4] = r.removeFromRight (54);                                   // GAIN
            c[3] = r.removeFromRight (46);                                   // H-KEY
            c[2] = r.removeFromRight (46);                                   // L-KEY
            c[1] = r.removeFromRight (46);                                   // ROOT
            c[0] = r;                                                        // NAME, the remainder

            // The swatch takes 10px off NAME in paint; kept out of the column
            // maths so the header and the rows lay out identically.
            return c;
        }

        static void drawCell (juce::Graphics& g, juce::Rectangle<int>& row,
                              juce::Rectangle<int> col, const juce::String& text)
        {
            // Columns were measured against the band, and `row` shares the band's
            // x, so a column is a rectangle with the row's y and the column's x
            // and width.
            const juce::Rectangle<int> cell (col.getX(), row.getY(), col.getWidth(), row.getHeight());
            g.drawText (text, cell.reduced (3, 0), juce::Justification::centredLeft, false);
        }

        juce::Colour zoneColour (int i) const
        {
            // ThemeColour is a handle (Theme.h:528), not a colour - it has
            // withAlpha/brighter/darker, which is what the 658 existing call
            // sites needed, but interpolation is not among them. So resolve to
            // juce::Colour first, through the conversion operator.
            const juce::Colour base = kAccentOsc.base;
            const juce::Colour tip  = kAccentOsc.tip;

            const float t = (float) (i % 4) / 3.0f;
            auto c = base.interpolatedWith (tip, t * 0.6f);
            return (i % 2) ? c.brighter (0.10f) : c.darker (0.08f);
        }

        // ------------------------------------------------------------------
        //  Members
        // ------------------------------------------------------------------
        ErraSynthAudioProcessor& proc_;
        sampleedit::ZoneTable table_;
        int bankVersion_ = -1;

        // The bottom band. Declared after proc_ so it can be built from proc_'s
        // engine in the initialiser list, and it is the only child component
        // this overlay has - the other two bands are painted.
        osui::NeuKeyboard keyboard_;

        Grab grab_ = Grab::none;
        int grabZone_ = -1;
        bool dragging_ = false;
        CursorKind cursor_ = CursorKind::normal;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SampleZoneOverlay)
    };
}
