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
// Visualisers.h brings the whole translation layer with it: zonesFromEngine /
// zoneEditToEngine (M2a), osui::kAccentOsc, and - through it - sample_source.h
// and ErraSynthAudioProcessor.h, so `vital::Sample` and `proc_.engine()` are
// both complete types here. One include, because that header already is the UI's
// single point of contact with the engine.
#include "Visualisers.h"

namespace osui
{
    class SampleZoneOverlay : public juce::Component,
                              private juce::Timer
    {
    public:
        explicit SampleZoneOverlay (ErraSynthAudioProcessor& proc)
            : proc_ (proc)
        {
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

        // The two lower bands scale with the window instead of being fixed
        // strips: a map pinned at 86px on a 1093px editor is a ribbon under a
        // field of empty table, and the picture is what this overlay is for.
        // The table keeps the remainder, which is the right way round - it is
        // the band that grows with the row count.
        int mapH() const  { return juce::jlimit (64, 170, bodyBand().getHeight() * 28 / 100); }
        int keysH() const { return juce::jlimit (58, 118, bodyBand().getHeight() * 15 / 100); }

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
            paintKeys (g);
        }

        void resized() override
        {
            // Nothing is a child component - the bands are painted - so resized
            // only exists to re-publish the geometry when the window changes,
            // which is when a probe reading taken at 1000px stops describing
            // 1200px.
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

            if (keysBand().contains (p))
            {
                if (! keysPlot().contains (p))
                    return;
                // A key press on the keyboard sets the *root* of the selected
                // zone. It is the one edit a keyboard wins at, and it is
                // deliberately a root set rather than a note: the overlay is a
                // mapping tool, not a player, and a preview note would need the
                // engine's note bus, which is a voice-level thing this class has
                // no business touching.
                grab_ = Grab::rootInKeys;
                grabZone_ = table_.selected;
                dragging_ = true;
                applyRootAt (p);
                return;
            }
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
                case Grab::rootInKeys:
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

            if (mapBand().contains (p))
            {
                const auto hit = hitZoneAt (p);
                if (hit.zone >= 0)
                    want = hit.edge ? CursorKind::resize : CursorKind::cross;
            }
            else if (keysBand().contains (p))
            {
                want = CursorKind::cross;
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

        enum class Grab { none, lowEdge, highEdge, rootInMap, rootInKeys };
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

            bankVersion_ = bv;
            table_ = zonesFromEngine (s);

            // A removal can leave the selection past the end - the engine clamps
            // its own copy, and this is the picture agreeing with it rather than
            // keeping a stale index alive one frame too long.
            if (! table_.empty())
                table_.selected = juce::jlimit (0, table_.count() - 1, table_.selected);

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
            else if (kind == Grab::rootInMap || kind == Grab::rootInKeys)
                s->setZoneRoot (z, r.root);
            else
                return;

            resync (true);
            publish ("commit");
        }

        void applyRootAt (juce::Point<int> p)
        {
            if (grabZone_ < 0 || grabZone_ >= table_.count())
                return;

            const auto plot = (grab_ == Grab::rootInKeys ? keysPlot() : mapPlot());
            auto& r = rowRef (grabZone_);
            r.root = keyAt (plot, p.x);
            repaint();
        }

        // ------------------------------------------------------------------
        //  Geometry helpers
        // ------------------------------------------------------------------
        static bool isBlackKey (int key)
        {
            switch (((key % 12) + 12) % 12)
            {
                case 1: case 3: case 6: case 8: case 10: return true;
                default: return false;
            }
        }

        static const char* noteName (int key)
        {
            static const char* const names[12] =
                { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            return names[((key % 12) + 12) % 12];
        }

        static juce::String noteLabel (int key)
        {
            return juce::String (noteName (key)) + juce::String (key / 12 - 1);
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

            g.setColour (kHeadingText);
            g.setFont (labelFont (12.0f));
            g.drawText ("ZONE MAP", band.reduced (kPad, 0), juce::Justification::centredLeft, false);

            g.setColour (kBodyText.withAlpha (0.55f));
            g.setFont (labelFont (10.0f));
            g.drawText (juce::String (table_.count()) + (table_.count() == 1 ? " zone" : " zones")
                            + "   ESC / x closes",
                        band.withTrimmedRight (kTitleH * 3), juce::Justification::centred, false);

            paintRoundButton (g, closeRect(), "x", true);
            paintRoundButton (g, plusRect(), "+", table_.count() < vital::Sample::kMaxZones);
            paintRoundButton (g, minusRect(), "-", table_.count() > 1);

            g.setColour (kAccentOsc.base.withAlpha (0.5f));
            g.fillRect (band.getX(), band.getBottom() - 1, band.getWidth(), 1);
        }

        void paintRoundButton (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& glyph,
                               bool enabled)
        {
            const auto rf = r.toFloat();
            g.setColour (kWidgetBg);
            g.fillRoundedRectangle (rf, 4.0f);
            g.setColour (kAccentOsc.base.withAlpha (enabled ? 0.55f : 0.18f));
            g.drawRoundedRectangle (rf, 4.0f, 1.0f);
            g.setColour (enabled ? kHeadingText : kBodyText.withAlpha (0.35f));
            g.setFont (labelFont (13.0f));
            g.drawText (glyph, r, juce::Justification::centred, false);
        }

        void paintTable (juce::Graphics& g)
        {
            auto band = tableBand();          // removeFromTop mutates it: not const
            if (band.getHeight() <= kHeadH)
                return;

            const auto cols = tableColumns (band);

            // Header
            auto head = band.removeFromTop (kHeadH);
            g.setColour (kBodyText.withAlpha (0.55f));
            g.setFont (labelFont (9.5f));
            drawCell (g, head, cols[0], "NAME");
            drawCell (g, head, cols[1], "ROOT");
            drawCell (g, head, cols[2], "L-KEY");
            drawCell (g, head, cols[3], "H-KEY");
            drawCell (g, head, cols[4], "GAIN");
            drawCell (g, head, cols[5], "AUDIO");

            g.setColour (kBodyText.withAlpha (0.18f));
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
                    g.setColour (kAccentOsc.base.withAlpha (0.22f));
                    g.fillRect (row);
                    g.setColour (kAccentOsc.base);
                    g.fillRect (row.getX(), row.getY(), 2, row.getHeight());
                }
                else if (i % 2 == 1)
                {
                    g.setColour (kWidgetBg.withAlpha (0.35f));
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

            paintBandLabel (g, band, "KEY MAP", "drag a block's edge for the range, its middle for root");

            // The plot's well, so an empty map still reads as "a map with
            // nothing in it" rather than as blank space.
            g.setColour (kWidgetBg.darker (0.25f));
            g.fillRect (plot);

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

                g.setColour (zoneColour (i).withAlpha (sel ? 0.90f : 0.55f));
                g.fillRoundedRectangle (b, 3.0f);

                g.setColour (sel ? kHeadingText : zoneColour (i).brighter (0.4f));
                g.drawRoundedRectangle (b, 3.0f, sel ? 1.6f : 1.0f);

                // The root marker: a triangle sitting on the block's floor at the
                // root's x, which is the one piece of the map's information that
                // has no other home (the number is in the table; its *place* is
                // here).
                const float rx = keyX (plot.toFloat(), table_.rows[(size_t) i].root);
                juce::Path tri;
                const float top = b.getBottom() - 12.0f;
                tri.addTriangle (rx, top, rx - 4.5f, b.getBottom() - 2.0f,
                                 rx + 4.5f, b.getBottom() - 2.0f);
                g.setColour (sel ? kHeadingText : kBodyText.withAlpha (0.85f));
                g.fillPath (tri);

                if (b.getWidth() > 46.0f)
                {
                    g.setColour (sel ? kHeadingText : kBodyText.withAlpha (0.85f));
                    g.setFont (labelFont (9.5f));
                    g.drawText (table_.rows[(size_t) i].name.isEmpty()
                                    ? juce::String ("Z") + juce::String (i + 1)
                                    : table_.rows[(size_t) i].name,
                                b.reduced (4.0f, 2.0f).withTrimmedBottom (12.0f),
                                juce::Justification::centred, false);
                }
            }

            g.setColour (kBodyText.withAlpha (0.22f));
            g.drawRect (plot, 1);
        }

        void paintKeys (juce::Graphics& g)
        {
            const auto band = keysBand();
            const auto plot = keysPlot();

            paintBandLabel (g, band, "ROOT PICKER",
                            "click a key to move the selected zone's root");

            // White keys first (full height), then black keys on top (shorter),
            // which is the standard piano layout and needs no component: the
            // whole keyboard is two loops here and a hit test that repeats the
            // same split.
            int whiteCount = 0;
            for (int k = 0; k <= kMidiMax; ++k)
                if (! isBlackKey (k))
                    ++whiteCount;

            const float w = whiteCount > 0 ? (float) plot.getWidth() / (float) whiteCount : 1.0f;
            const float whiteH = (float) plot.getHeight();
            const float blackW = w * 0.62f;
            const float blackH = whiteH * 0.62f;

            int wi = 0;
            for (int k = 0; k <= kMidiMax; ++k)
            {
                if (isBlackKey (k))
                    continue;

                const juce::Rectangle<float> key ((float) plot.getX() + wi * w, (float) plot.getY(),
                                                  w, whiteH);
                g.setColour (coverForKey (k) ? kAccentOsc.base.withAlpha (0.55f)
                                             : juce::Colour (0xffe8e8ee));
                g.fillRect (key);

                g.setColour (kWidgetBg);
                g.drawRect (key, 0.6f);

                // Name every C - the only label that fits at 5-6px per key.
                if (k % 12 == 0)
                {
                    g.setColour (kWidgetBg.withAlpha (0.75f));
                    g.setFont (labelFont (7.5f));
                    g.drawText (noteLabel (k), key.reduced (0.0f, 2.0f),
                                juce::Justification::bottom, false);
                }

                ++wi;
            }

            wi = 0;
            for (int k = 0; k <= kMidiMax; ++k)
            {
                if (isBlackKey (k))
                {
                    const float x = (float) plot.getX() + wi * w - blackW * 0.5f;
                    const juce::Rectangle<float> key (x, (float) plot.getY(), blackW, blackH);
                    g.setColour (coverForKey (k) ? kAccentOsc.tip
                                                 : juce::Colour (0xff20202a));
                    g.fillRect (key);
                }
                else
                {
                    ++wi;
                }
            }

            // The selected zone's root, marked on the keyboard too: the keyboard
            // is a picker, and a picker with no "you are here" is a guess.
            if (table_.selected >= 0 && table_.selected < table_.count())
            {
                const int root = table_.rows[(size_t) table_.selected].root;
                const float rx = keyX (plot.toFloat(), root) + w * 0.5f;
                g.setColour (kAccentOsc.base);
                g.fillRect (rx - 1.0f, (float) plot.getY(), 2.0f, whiteH);
            }

            g.setColour (kBodyText.withAlpha (0.22f));
            g.drawRect (plot, 1);
        }

        void paintBandLabel (juce::Graphics& g, juce::Rectangle<int> band,
                             const juce::String& title, const juce::String& hint)
        {
            auto strip = band.removeFromTop (kBandLabelH).reduced (kPad, 0);
            g.setColour (kBodyText.withAlpha (0.5f));
            g.setFont (labelFont (9.0f));
            g.drawText (title, strip, juce::Justification::centredLeft, false);

            g.setColour (kBodyText.withAlpha (0.30f));
            g.drawText (hint, strip, juce::Justification::centredRight, false);
        }

        // Is `key` inside some zone other than the selected one? Used only to
        // tint the keyboard, so the selected zone's coverage reads against
        // everyone else's without a legend.
        bool coverForKey (int key) const
        {
            for (int i = 0; i < table_.count(); ++i)
            {
                if (i == table_.selected)
                    continue;
                const auto& r = table_.rows[(size_t) i];
                if (key >= r.lowKey && key <= r.highKey)
                    return true;
            }
            return false;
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

        Grab grab_ = Grab::none;
        int grabZone_ = -1;
        bool dragging_ = false;
        CursorKind cursor_ = CursorKind::normal;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SampleZoneOverlay)
    };
}
