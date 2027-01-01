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
//    keys    play the mapped notes. With a single zone the keyboard also sets
//            its root. With multiple zones, edit roots in the table or map.
//
//  What writes, and what does not
//  ------------------------------
//  Every write goes through the engine's own setters, one call each, never
//  through an edited copy of the table: the engine is the one that has to keep
//  the key map and the play windows consistent with the table
//  (_notes/docs/SAMPLER_ZONE_PLAN.md 3.14). During a drag only the local snapshot moves
//  - that is what keeps the block under the mouse - and the engine is told once,
//  on release. A second of dragging is therefore one republish of the bank, not
//  one per pixel, and the timer that watches for outside changes stands down
//  while the button is down so it cannot pull the table out from under the drag.
//
//  Deliberately absent, and where it went
//  --------------------------------------
//  A right-click Split/Delete menu, and the list view that takes over past ~16
//  zones (_notes/docs/SAMPLER_ZONE_PLAN.md 4.3 / 4.4), are M2c. The engine calls they
//  would need all exist; what is missing is the gesture design, and guessing it
//  costs more than leaving it out of the first pass.
//
//  Two things used to be on that list and are in now: the numeric entry boxes
//  (every column takes a typed number, with the up/down arrows beside it) and
//  the AUTO button, which arrives with section 10's second decision - a zone's
//  root and its key range are independent, and AUTO only supplies a starting
//  point over the top of them.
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
#include "Menu.h"                  // osui::menu: one way to open a popup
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
// The range handle that sits on the keys. It carries the geometry both classes
// use to find a key on the keyboard, so this file asks it rather than keeping a
// second copy - the handle has to land on the same key the keyboard drew.
#include "ZoneRangeBar.h"
// Visualisers.h brings the whole translation layer with it: zonesFromEngine /
// zoneEditToEngine (M2a), osui::kAccentOsc, and - through it - sample_source.h
// and ErraSynthAudioProcessor.h, so `vital::Sample` and `proc_.engine()` are
// both complete types here. One include, because that header already is the UI's
// single point of contact with the engine.
#include "Visualisers.h"
#include "Audio/ZoneOffsets.h"

namespace osui
{
    class SampleZoneOverlay : public juce::Component,
                              public juce::TooltipClient,
                              private juce::Timer,
                              private juce::ChangeListener,
                              private juce::KeyListener
    {
    public:
        explicit SampleZoneOverlay (ErraSynthAudioProcessor& proc)
            : proc_ (proc),
              keyboard_ (*this),
              bar_ (keyboard_)
        {
            jassert (proc.engine().getKeyboardState() != nullptr);
            keyboard_.setOctaveForMiddleC (SampleView::middleC);
            addChildComponent (fine_);
            addChildComponent (pan_);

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
            //  JUCE plays each key on click or drag. ZoneRangeBar handles range
            //  edits separately and takes the mouse only over its handles.
            // ------------------------------------------------------------------
            // The same six colours, section tag and key width the piano under
            // the pages gets - one call, so the two cannot drift.
            dressKeyboard (keyboard_);
            keyboard_.setLowestVisibleKey (36);          // C1 with middle C = C3
            keyboard_.setScrollButtonsVisible (true);    // the < and > at each end
            keyboard_.onKeyTap = [this] (int note) { setRootFromKey (note); };

            // Escape, Delete, +, - and the up/down arrows are the overlay's, and
            // a focused MidiKeyboardComponent claims all of them for its
            // computer-keyboard mapping. Keep typing on the performance strip.
            keyboard_.setWantsKeyboardFocus (false);

            // The component scrolls itself, and the zone strip and the root mark
            // are drawn on top of it by this class - so a scroll has to repaint
            // them. Nothing else about it is a ChangeBroadcaster.
            keyboard_.addChangeListener (this);
            addAndMakeVisible (keyboard_);

            // ------------------------------------------------------------------
            //  The range handle, above the keys.
            //
            //  It is a component and not another paintOverChildren pass for one
            //  reason: a strip drawn over a child component is a strip nobody can
            //  grab, because the child takes the mouse first. ZoneRangeBar's
            //  hitTest answers true only for the strip and its two end handles, so
            //  a press on a key still reaches the key - the band stays playable
            //  with a range control sitting on it.
            //
            //  It writes nothing. A drag moves the bar's own copy of the range and
            //  tells this object; the release comes back to commitRow(), the same
            //  single write the map's two edge drags already make.
            // ------------------------------------------------------------------
            bar_.onDrag = [this] (int lo, int hi)
            {
                // The snapshot follows the drag, so a resync landing mid-drag
                // cannot pull the range back to where the drag started.
                if (table_.selected < 0 || table_.selected >= table_.count())
                    return;

                auto& r = table_.rows[(size_t) table_.selected];
                r.lowKey = lo;
                r.highKey = hi;
                repaint();
            };

            bar_.onCommit = [this] (int, int)
            {
                if (table_.selected < 0 || table_.selected >= table_.count())
                    return;

                // Grab::lowEdge is how commitRow spells "the range changed" - the
                // same write the map's edges make, so a range dragged here and a
                // range dragged on the map cannot end up written differently.
                commitRow (table_.selected, Grab::lowEdge);
            };

            addAndMakeVisible (bar_);      // after the keyboard, so it is on top

            // ------------------------------------------------------------------
            //  The table's cell field. Hidden until a cell is opened, and painted
            //  in this sheet's colours rather than left to the LookAndFeel: the
            //  editor's LookAndFeel is ErraSynth's own, but a stock field outline
            //  over a dark plate reads as borrowed - the same complaint that made
            //  this overlay self-drawn (TtwtPrompt, above). skinColour rather
            //  than setColour, so the field follows a skin change like everything
            //  else on the screen.
            // ------------------------------------------------------------------
            edit_.setMultiLine (false);
            edit_.setJustification (juce::Justification::centredLeft);
            edit_.setIndents (3, 1);
            edit_.setFont (valueFont (12.0f));
            edit_.setBorder (juce::BorderSize<int> (1));
            edit_.addKeyListener (this);

            edit_.onReturnKey = [this] { commitCellEditor(); };
            edit_.onEscapeKey = [this] { closeCellEditor (false); };

            // Clicking the map, the keys, or another page takes the focus away:
            // the typed value is written rather than dropped. That is the whole
            // difference between "Enter commits" and "Enter is the only way to
            // commit".
            edit_.onFocusLost = [this] { commitCellEditor(); };

            ostheme::skinColour (edit_, juce::TextEditor::backgroundColourId, kWidgetBg);
            ostheme::skinColour (edit_, juce::TextEditor::textColourId, kHeadingText);
            ostheme::skinColour (edit_, juce::TextEditor::highlightColourId, kAccentOsc.base, 0.30f);
            ostheme::skinColour (edit_, juce::TextEditor::highlightedTextColourId, kHeadingText);
            ostheme::skinColour (edit_, juce::TextEditor::outlineColourId, kAccentOsc.base);
            ostheme::skinColour (edit_, juce::TextEditor::focusedOutlineColourId, kAccentOsc.base);
            ostheme::skinColour (edit_, juce::CaretComponent::caretColourId, kAccentOsc.base);

            // No drop shadow: it is a 17px box on a dark plate, not a dialog.
            edit_.setColour (juce::TextEditor::shadowColourId, juce::Colours::transparentBlack);

            addAndMakeVisible (edit_);
            edit_.setVisible (false);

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

        void visibilityChanged() override
        {
            if (! isVisible()) { fine_.finish(); pan_.finish(); }
            else resync (false);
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
        //  Compact: the same table, in a page-sized rectangle
        // ------------------------------------------------------------------
        //  This class used to be one thing only - a sheet laid over the whole
        //  window, opened from the name strip's dot and closed again. It is now
        //  also the SAMPLE page's own picture: the dot flips the waveform's
        //  rectangle over to this table and back, so nothing gets opened and
        //  nothing gets closed, and the page it belongs to stays on screen
        //  around it.
        //
        //  Three bands are dropped rather than scaled down, and each is dropped
        //  because something else already says it:
        //
        //    title    the page's own name strip carries the dot that got you
        //             here; a title inside the picture it titles is a caption
        //             on a caption
        //    map      it draws key ranges on the same axis the per-row strip
        //             already draws them on. At this height the rows cannot
        //             spare the 64px mapH() would take, and what it would add is
        //             a second drawing of what every row shows anyway
        //    "KEYS"   the heading over the keyboard: 15px of a 61px band for a
        //             word over something that is unmistakably a keyboard
        //
        //  So compact is not "the sheet, smaller". It is the sheet with the
        //  three bands that repeat another band's information taken out, and
        //  what they were using handed to the rows.
        void setCompact (bool shouldBeCompact)
        {
            if (compact_ == shouldBeCompact)
                return;

            compact_ = shouldBeCompact;
            keyboard_.externalLabels = compact_;
            scroll_ = 0;                  // the band just changed height
            resized();
            repaint();
        }

        bool compact() const { return compact_; }

        // ------------------------------------------------------------------
        //  Geometry. One place decides where the three bands are, and paint,
        //  hit testing and the published probe all read it - so a click cannot
        //  land in a band other than the one it was aimed at, which is the
        //  failure mode of a layout written three times.
        // ------------------------------------------------------------------
        juce::Rectangle<int> titleBand() const { return getLocalBounds().removeFromTop (titleH()); }
        juce::Rectangle<int> bodyBand() const  { return getLocalBounds().withTrimmedTop (titleH()); }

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

            //  Compact is a rectangle on a page rather than a sheet over the
            //  window, so it gets a margin. The bands stay inset by the same
            //  amount as each other, which is what keeps the strip's axis and
            //  the keyboard's the same axis after the margin moves either.
            return compact_ ? b.reduced (kPad, wide() ? 2 : kPad) : b;
        }

        //  The map scales with the window; the keyboard does not, because it is
        //  now the same component the piano under the pages is and that one is
        //  exactly osui::metrics::kKeyboardHeight tall (ErraSynthEditor.cpp:4161).
        //  A band that was 92px in one window and 76 in another would be "a
        //  keyboard like ours" again, which is the thing this replaced. Only the
        //  label strip above it belongs to the overlay.
        //  The title band is the first of the three things compact gives up. The
        //  SAMPLE page already has a name strip carrying the dot that turned
        //  this on, and a title inside the picture it titles is a caption on a
        //  caption - so the band collapses rather than shrinking: no "ZONE MAP"
        //  heading, no close disc (the dot and Escape both already mean "back").
        //
        //  It does not collapse to *nothing* any more. That took + / - / AUTO
        //  with it, and those are not captions - they are the only way to add a
        //  zone at all, because this table is the page's face rather than a
        //  sheet with a header. A user who asked "how do I add a second
        //  waveform" had been answered with an entry point that did not exist.
        //  24px buys three 18px discs and costs the table one row when it is
        //  full, which is the trade.
        int titleH() const { return compact_ ? kCompactTitleH : kTitleH; }

        //  Section 4.4's third decision: past ~16 zones a 4px block is not
        //  something you can point at, and the table is the better instrument.
        //  So the map does not go away - the shape of the table is still the one
        //  thing a table cannot answer - it goes to its floor and hands the rest
        //  of the height to the rows. The threshold is the decision's own "~16".
        bool denseZones() const { return table_.count() > kDenseZones; }


        //  The discs' edge, in whichever band is actually on screen. Compact's
        //  band is two pixels shorter than the sheet's and removeFromRight(26)
        //  on a 24px band would take a slice of the first table row with it.
        int buttonH() const { return juce::jmin (kTitleH, titleH()); }

        int mapH() const
        {
            if (compact_)
                return 0;

            //  Past the dense threshold the map is at its floor and the rows get
            //  everything else - see denseZones().
            if (denseZones())
                return kDenseMapH;

            return juce::jlimit (kDenseMapH, 170, bodyBand().getHeight() * 28 / 100);
        }
        int keysH() const { return wide() ? 43 : compact_ ? kCompactKeysH : (kBandLabelH + osui::metrics::kKeyboardHeight); }

        // The map's drawing area, below its own little label strip. It is a
        // window onto the keyboard band: same x for the same key, so a block
        // here sits directly over the keys whose range it draws. mapKeyX() is
        // that one conversion and this rectangle is what it is anchored to.
        juce::Rectangle<int> mapPlot() const
        {
            return mapBand().withTrimmedTop (kBandLabelH).reduced (kPad, 0);
        }

        juce::Rectangle<int> keysPlot() const
        {
            //  The "KEYS" heading above the keyboard is the third thing compact
            //  gives up. It is a heading over a band that is obviously a
            //  keyboard, and at this height it would be taking 15 of the 61
            //  pixels the band has for a word.
            auto b = keysBand();
            if (wide()) b.setLeft (mapStart() - kPad);
            if (! compact_)
                b = b.withTrimmedTop (kBandLabelH);
            else
                b = b.withTrimmedBottom (kScaleH);

            return b.reduced (kPad, 0);
        }

        // The title bar's three round buttons, right aligned. Published so the
        // probe and the hit test agree on where they are. The close button owns
        // the rightmost slot (the corner every window puts it in), which is why
        // + and - now sit one slot further left than they did before it existed.
        juce::Rectangle<int> closeRect() const
        {
            //  Compact has no close disc: the dot that opened this face and
            //  Escape both already mean "back", and a third affordance in the
            //  corner of a table that is part of a page would be an x on
            //  something that is not a window.
            if (compact_)
                return {};

            return titleBand().removeFromRight (buttonH()).reduced (3);
        }

        juce::Rectangle<int> plusRect() const
        {
            auto t = titleBand();
            const int h = buttonH();

            //  On the sheet the close disc owns the rightmost slot; in compact
            //  there is no close disc, so + takes it and - and AUTO move one
            //  slot right. Everything is still cut from the right, so the two
            //  layouts cannot drift into different orderings.
            if (! compact_)
                t.removeFromRight (h);

            return t.removeFromRight (h).reduced (3);
        }

        juce::Rectangle<int> minusRect() const
        {
            auto t = titleBand();
            const int h = buttonH();

            if (! compact_)
                t.removeFromRight (h);

            t.removeFromRight (h);
            return t.removeFromRight (h).reduced (3);
        }

        // The AUTO button, carved out of the band only *after* the three discs,
        // which is what keeps them where they were: a rectangle taken from the
        // right does not know what comes off next, so - / + / x keep the exact
        // pixels they had and a probe already aiming at the plus button still
        // lands on the plus button.
        juce::Rectangle<int> autoMapRect() const
        {
            auto t = titleBand();
            const int h = buttonH();

            t.removeFromRight (compact_ ? h * 2 : h * 3);
            return t.removeFromRight (kAutoMapW).reduced (3);
        }

        // A zone's block on the map: low_key..high_key inclusive, as pixel
        // columns. Shared by paint and the map's hit test, so a block drawn at
        // one place is the block a click lands in.
        //
        // The two edges are the low key's left and the high key's *right*, not
        // the left of high_key + 1: a black key's rectangle is narrower than
        // the white key it sits in, so "the next key's left edge" lands inside
        // the key above it when that key is a C and the next is a C#. KeyEdge
        // is the same pair ZoneRangeBar uses for the strip it draws on the
        // keys below, which is what makes a block here and a strip there two
        // drawings of one range rather than two ranges.
        juce::Rectangle<float> zoneBlock (int i) const
        {
            const auto plot = mapPlot().toFloat();
            const auto& r = table_.rows[(size_t) i];
            const float x0 = mapKeyX (r.lowKey,  zonebar::KeyEdge::left);
            const float x1 = mapKeyX (r.highKey, zonebar::KeyEdge::right);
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

            //  Every rectangle in this line is in *logical screen* space, which
            //  is the project's convention (wtname / wtzslot / fxedit say
            //  "screen") and the space a mouse takes once it is multiplied by
            //  the scale. That needs an origin, and there is none until the
            //  window is on the desktop: with no peer, getScreenBounds()
            //  answers with the *local* rectangle - measured here as
            //  `ovl=0 0 1060 701  peer=0` while the table was really drawn at
            //  bitmap y=78 of a window whose client sat at physical y=435,
            //  with the editor 26px below the client top behind the
            //  standalone build's own strip. A probe that believed that origin
            //  pressed 359px above the window and the click landed on the
            //  desktop, so the failure looked like "the press never reached a
            //  cell" with no line in the log to say why.
            //
            //  So the rectangles are published only once there is a peer to
            //  ask, and before that the line says frame=unplaced and carries
            //  none of them - a fact a reader can act on, rather than a number
            //  it would trust. zoneoverlay placed is the first line that has
            //  them; see timerCallback. A host is the same story one level
            //  out: the editor has a peer as soon as the DAW shows it.
            const auto frame = getScreenBounds().getTopLeft();
            const bool placed = getPeer() != nullptr;

            if (placed)
            {
                line += "  frame=" + juce::String (frame.getX())
                      + "," + juce::String (frame.getY());

                //  Both plots, whole. The map and the keyboard are drawn on one
                //  axis now, so a reader that means to check that has to be able
                //  to crop both bands - and a test that takes a band's height
                //  from a constant in this file is a test that is wrong the day
                //  the constant moves. These are the rectangles resized() hands
                //  the keyboard and paintMap the panel, not a second measurement
                //  of them.
                line += "  mapX=" + juce::String (frame.getX() + mapPlot().getX())
                      + " mapY=" + juce::String (frame.getY() + mapPlot().getY())
                      + " mapW=" + juce::String (mapPlot().getWidth())
                      + " mapH=" + juce::String (mapPlot().getHeight())
                      + " keysX=" + juce::String (frame.getX() + keysPlot().getX())
                      + " keysY=" + juce::String (frame.getY() + keysPlot().getY())
                      + " keysW=" + juce::String (keysPlot().getWidth())
                      + " keysH=" + juce::String (keysPlot().getHeight());

                // The table's own geometry, so a probe can aim at a cell
                // instead of deriving one from a screenshot - the same reason
                // the map publishes its plot. Rows are headH down plus pitch
                // each, and a pitch is a row of numbers (rowH) with its range
                // strip (stripH) under it: a probe that only knew rowH would
                // aim one strip further down on every row. Columns are one
                // entry per editable column, as screen x : width.
                const auto tb = tableBand();
                const auto cols = tableColumns (tb);
                const int bandX = frame.getX() + tb.getX();
                const int bandY = frame.getY() + tb.getY();

                line += "  table=" + juce::String (bandX) + "," + juce::String (bandY)
                      + "," + juce::String (tb.getWidth())
                      + "," + juce::String (kHeadH) + "," + juce::String (cellHeight())
                      + "," + juce::String (rowPitch()) + "," + juce::String (kSpinW);

                for (int i = kColRoot; i <= kColGain; ++i)
                    line += "  c" + juce::String (i) + "="
                          + juce::String (bandX + cols[(size_t) i].getX() - tb.getX())
                          + ":" + juce::String (cols[(size_t) i].getWidth());

                //  The keyboard's window, and where the selected zone's block
                //  lands in it - the two numbers that let a reader say "the map
                //  followed the keyboard" without measuring either axis for
                //  itself. `mwin` is the note the band starts at, so a scroll
                //  shows up in the log as a changed number rather than as a
                //  changed picture, and `blk` is the same rectangle paintMap
                //  fills (zoneBlock), in screen x : width like the columns. The
                //  keyboard is only asked once it has a width: before the first
                //  layout there is no key under any pixel, and zonebar::keyX
                //  says so by answering -1.
                line += "  mwin=" + juce::String (keyboard_.getLowestVisibleKey());

                //  The keyboard's own scale, published because "does the strip
                //  show every zone" is a question about how many semitones the
                //  window holds, and that is not visible in a screenshot of a
                //  keyboard whose key labels thin out as the keys get narrow.
                //  keytotal/keyw is the white-key count the component is
                //  laying out, which is the number layoutKeyboard() scales
                //  against - so a strip that still loses a zone can be told
                //  apart from one that does not by these three numbers alone.
                line += "  keyw=" + juce::String (keyboard_.getKeyWidth(), 2)
                      + " keytotal=" + juce::String (keyboard_.getTotalKeyboardWidth(), 1);

                //  The strip's own geometry, for the same reason the map publishes
                //  its plot: a probe that means to take hold of a row's range has to
                //  aim at the pixel its handle is drawn on, and deriving that from
                //  the map's block is the same arithmetic done a second time - which
                //  is how it goes wrong the day one of the two insets moves.
                //  `striptrack` is the x the groove spans, and `sx<i>` is row i's
                //  two ends unclipped, so comparing an end against the track is what
                //  says whether it has a handle at all (stripGripShown).
                const auto stx = stripTrackX();
                line += "  striptrack=" + juce::String (frame.getX() + stx.getStart())
                      + ":" + juce::String (frame.getX() + stx.getEnd());

                for (int i = 0; i < table_.count(); ++i)
                    line += "  sx" + juce::String (i) + "="
                          + juce::String (frame.getX() + juce::roundToInt (stripEdgeX (i, true)))
                          + ":" + juce::String (frame.getX()
                                                + juce::roundToInt (stripEdgeX (i, false)));

                if (keyboard_.getWidth() > 1
                    && table_.selected >= 0 && table_.selected < table_.count())
                {
                    const auto b = zoneBlock (table_.selected);
                    line += "  blk=" + juce::String (frame.getX() + juce::roundToInt (b.getX()))
                          + ":" + juce::String (juce::roundToInt (b.getWidth()));
                }

                //  The title band's AUTO button, so a probe can press it the way it
                //  presses a cell or a strip handle - by the rectangle the painter
                //  used, rather than by measuring it out of a screenshot. `autoon`
                //  travels with it because the enabled state is a decision this file
                //  makes (zonesAreEven) and nothing about a picture reveals it: a
                //  dimmed word and a lit one are the same pixels to a reader that
                //  does not already know the difference.
                const auto am = autoMapRect();
                line += "  automap=" + juce::String (frame.getX() + am.getX())
                      + "," + juce::String (frame.getY() + am.getY())
                      + "," + juce::String (am.getWidth())
                      + "," + juce::String (am.getHeight())
                      + "  autoon=" + juce::String (zonesAreEven() ? 0 : 1);
            }
            else
            {
                line += "  frame=unplaced";
            }

            // The open cell travels with the line either way: "the field is on
            // row 2's gain" is a fact in the log rather than an inference from
            // a picture, and it is readable before the window is up.
            line += "  cell=" + juce::String (editRow_) + ":" + juce::String (editCol_);

            //  The scroll offset, and how far it can go. Published for the same
            //  reason the table's own geometry is: "the row I aimed at is not
            //  the row the press landed on" is a question about two numbers, and
            //  a reader deriving the offset from a screenshot gets it wrong by
            //  exactly one row. `scrolled` says whether this band scrolls at all,
            //  which is what tells a probe that a table of three rows in a
            //  200px band has nowhere to go rather than that the wheel is dead.
            line += "  scroll=" + juce::String (scroll_)
                  + " maxscroll=" + juce::String (maxScroll())
                  + " rows=" + juce::String (tableRowsH() / juce::jmax (1, rowPitch()));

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

            //  The layout itself is layOutZonesEvenly(), which the AUTO button
            //  also uses: a seed and a press of AUTO are the same intention
            //  ("cover the keyboard evenly"), and a second loop computing it
            //  would be a second place to change the day the rule moves.
            layOutZonesEvenly();

            s->selectZone (0);
            resync (true);
            publish ("seed");
        }

        // ------------------------------------------------------------------
        //  AUTO: the even layout, defined once
        // ------------------------------------------------------------------
        //  Ranges are contiguous and equal to within a key, and each root is the
        //  key its own range is centred on. Nothing is *locked* there: the ranges
        //  stay free to drag anywhere afterwards, and root is not constrained to
        //  its range at all - the engine never looks at the two together
        //  (`zone_root` at sample_source.cpp:719 feeds the transpose and nothing
        //  else), so a root outside its zone's range simply transposes by that
        //  root. That decoupling is the point (_notes/docs/SAMPLER_ZONE_PLAN.md 6, 10);
        //  AUTO only supplies the starting point.
        //
        //  Three callers need this arithmetic - the seed, the button, and the
        //  button's own enabled state - which is exactly why it is one function
        //  and not three copies of the same division.
        static void evenSpan (int i, int have, int& lo, int& hi, int& root)
        {
            lo   = ((kMidiMax + 1) * i) / have;
            hi   = ((kMidiMax + 1) * (i + 1)) / have - 1;

            //  The one case where "the centre of the range" is the wrong answer
            //  is the case where there is one range: (0 + 127) / 2 is 63, so
            //  auto-mapping a one-zone table would transpose the sample three
            //  semitones - and a button whose only visible effect on a fresh
            //  table is to detune it is not one anybody presses twice. 60 is
            //  middle C, the engine's own default root, and what section 1 of
            //  _notes/docs/SAMPLER_ZONE_PLAN.md says the default zone carries, so this
            //  is the same table rather than a second opinion about it.
            root = (have == 1) ? kMidiCentre : (lo + hi) / 2;
        }

        //  True when every row already sits where evenSpan() would put it. This
        //  is the AUTO button's enabled state, and it is why pressing AUTO on a
        //  freshly seeded table writes nothing rather than rewriting a couple of
        //  hundred identical numbers.
        bool zonesAreEven() const
        {
            if (table_.empty())
                return true;             // no table, nothing to lay out

            for (int i = 0; i < table_.count(); ++i)
            {
                int lo = 0, hi = 0, root = 0;
                evenSpan (i, table_.count(), lo, hi, root);

                const auto& r = table_.rows[(size_t) i];
                if (r.lowKey != lo || r.highKey != hi || r.root != root)
                    return false;
            }
            return true;
        }

        //  Writes the layout, and answers whether it had to. It does not resync:
        //  its callers publish different things ("seed", "automap") over the same
        //  sync, and a resync in here would give the seed a second one for
        //  nothing.
        bool layOutZonesEvenly()
        {
            auto* s = proc_.engine().getSample();
            if (s == nullptr)
                return false;

            const int have = s->zoneCount();
            if (have <= 0)
                return false;

            //  Compared against the snapshot rather than written blindly: each of
            //  these setters clones the bank and bumps the bank version, so a
            //  second press on an even table would bump it 2n times and wake the
            //  zone bar, the sample page and whatever watches the bank, for a
            //  table that did not change. resync() refreshes the snapshot after
            //  every edit, so it holds the engine's own numbers - and a table
            //  that has not been synced yet reads as "changed", which is the
            //  safe direction to be wrong in.
            const bool known = (table_.count() == have);
            if (proc_.moduleEditBusy() || (known && zonesAreEven()))
                return false;

            erra_sample::ZoneEdit change (proc_);
            bool wrote = false;
            for (int i = 0; i < have; ++i)
            {
                int lo = 0, hi = 0, root = 0;
                evenSpan (i, have, lo, hi, root);

                if (known)
                {
                    const auto& r = table_.rows[(size_t) i];
                    if (r.lowKey == lo && r.highKey == hi && r.root == root)
                        continue;
                }

                s->setZoneRange (i, lo, hi);
                s->setZoneRoot (i, root);
                wrote = true;
            }
            return wrote;
        }

        void autoMap()
        {
            if (! layOutZonesEvenly())
            {
                //  A refusal is published for the same reason removeSelectedZone
                //  publishes "remove-refused": "I pressed it and nothing moved"
                //  is otherwise indistinguishable from a dead button - in the log
                //  and on screen alike.
                publish ("automap-refused");
                return;
            }

            resync (true);
            publish ("automap");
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
            g.setColour (compact_ ? juce::Colour (kPlotBg) : kWidgetBg.darker (0.35f));
            g.fillRect (bounds);

            //  Compact drops the title band and the map band - see setCompact()
            //  for why each of them is the band that repeats something the table
            //  or the page already says. It does not drop the buttons: see
            //  titleH() for why they came back and what that costs.
            if (! compact_)
            {
                paintTitle (g);
                paintMap (g);
            }
            else
            {
                paintActions (g);
                // Octave names need more room than one key at 128 notes across.
                const auto scale = keysBand().removeFromBottom (kScaleH);
                g.setFont (labelFont (11.0f));
                g.setColour (kBodyText);
                for (int key = 0; key <= kMidiMax; key += 12)
                {
                    const int x = juce::roundToInt (mapKeyX (key, zonebar::KeyEdge::centre));
                    g.drawText (noteLabel (key), juce::jmax (0, x - 12), scale.getY(), 24, kScaleH,
                                juce::Justification::centred, false);
                }
            }

            paintTable (g);
            // No paintKeys() and no paintOverChildren(): the keyboard band is a
            // child component now and draws itself, and the zone strip above it is
            // ZoneRangeBar - a component as well, because what is painted over a
            // child component is what nobody can grab.
        }

        // The two marks the old hand-drawn keyboard carried that were about the
        // *table* rather than about the instrument - the selected zone's range as
        // a strip along the top of the keys, and its root as a bar - moved into
        // ZoneRangeBar when the range became draggable. They are drawn by the
        // component that also hit-tests them, so what you see and what you can
        // grab cannot drift apart. What this class still owes them is the data,
        // and this is the one place it is handed over.
        void pushZoneToBar()
        {
            if (table_.selected < 0 || table_.selected >= table_.count())
            {
                bar_.setVisible (false);
                return;
            }

            const auto& r = table_.rows[(size_t) table_.selected];
            bar_.setZone (r.lowKey, r.highKey, r.root, table_.count() > 1);
            bar_.setZoneColour (zoneColour (table_.selected));
            bar_.setVisible (true);
        }

        //  The keyboard band, in the one place that decides how wide a key is.
        //
        //  In the wide band this is a playable keyboard: a fixed key width, more
        //  keys than fit, and the two arrows for scrolling onto the rest. The
        //  map above is what shows a zone's range there, and it is drawn on this
        //  same axis, so a range that is scrolled off is off in both drawings
        //  and the arrows are how you get to it.
        //
        //  The compact band has no map, so each row's strip is the only drawing
        //  of its range - and a keyboard windowed onto 44 of the 128 keys left
        //  two thirds of an evenly split table with no bar at all: three rows,
        //  one range visible, which reads as "these rows have no range" rather
        //  than as "scroll to find them". So the narrow band fits the whole
        //  keyboard instead. The keys become a ruler rather than an instrument,
        //  which is what a 46px band was going to be whatever its key width, and
        //  every row's strip then lands somewhere on the bar.
        void layoutKeyboard()
        {
            const auto plot = keysPlot();
            keyboard_.setBounds (plot);
            keyboard_.setScrollButtonsVisible (! compact_);

            if (! compact_ || plot.getWidth() <= 1)
                return;

            //  The scale from "the whole keyboard at today's key width" to the
            //  band, asked of the component rather than counted out as 75 white
            //  keys here. total/keyWidth is that count and does not itself move
            //  with keyWidth, so a later call after a resize lands on the same
            //  width rather than shrinking by the ratio a second time.
            const float keyW  = juce::jmax (1.0f, keyboard_.getKeyWidth());
            const float total = keyboard_.getTotalKeyboardWidth();

            if (total > 1.0f)
                keyboard_.setKeyWidth ((float) plot.getWidth() * keyW / total);

            keyboard_.setLowestVisibleKey (0);
        }

        void resized() override
        {
            auto offsets = offsetArea();
            fine_.setVisible (! offsets.isEmpty());
            pan_.setVisible (! offsets.isEmpty());
            fine_.setBounds (offsets.removeFromLeft (86));
            pan_.setBounds (offsets.withTrimmedLeft (5));

            // The two child components are the whole of the bottom band - the
            // rest of the bands are painted - so this is where they get their
            // rectangles. Same rectangle for both: the handle is positioned by
            // asking the keyboard where its keys are, which only works while the
            // two agree about where "here" is.
            layoutKeyboard();
            bar_.setBounds (keysPlot());

            //  A resize can leave the rows scrolled past the end of a band that
            //  has just got shorter, and this is the second way maxScroll()
            //  changes - the wheel is the first - so the clamp belongs here
            //  rather than in the one handler that happens to move it.
            scroll_ = juce::jlimit (0, maxScroll(), scroll_);
            if (wide())
            {
                scroll_ -= scroll_ % rowPitch();
                ensureRowVisible (editRow_ >= 0 ? editRow_ : table_.selected);
            }

            // A field on a cell is placed by the same geometry the number was
            // drawn with, so a window resize keeps it over the cell it is
            // editing - and a row that is no longer there takes its field with
            // it, rather than leaving a box over whatever moved up into it.
            if (editRow_ >= 0)
            {
                if (editRow_ < table_.count())
                    edit_.setBounds (cellBounds (editRow_, editCol_).reduced (1));
                else
                    closeCellEditor (false);
            }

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
                // A field on a cell is committed before any of these, because
                // + and - change the table the field's row index is about: a
                // typed value is written first, and only then is the row taken
                // away. Nothing is lost by pressing + straight after typing.
                closeCellEditor (true);

                // Close first, and note it is safe to call onClose from here:
                // the editor's handler is deferred through callAsync (see
                // openZoneOverlay), so this object is still alive when this
                // returns and JUCE can finish the click it started.
                if (closeRect().contains (p))      { if (onClose) onClose(); return; }
                if (plusRect().contains (p))       { addZone(); return; }
                if (minusRect().contains (p))      { removeSelectedZone(); return; }
                if (autoMapRect().contains (p))    { autoMap(); return; }
                return;
            }

            //  A right-click is a menu, not a press. Asked before the bands' own
            //  branches so that a menu press on a number cell does not open a
            //  field as well, and it picks a row first in both cases: a menu
            //  whose "Delete zone" applied to some other row than the one under
            //  the pointer would be the worst kind of surprise.
            if (e.mods.isPopupMenu())
            {
                if (tableBand().contains (p))
                {
                    const int row = rowAt (p);
                    if (row >= 0)
                    {
                        selectRow (row);
                        //  A row of numbers has no key axis, so the cut it can
                        //  offer is its root - the one key the row already names
                        //  as its own centre. The map does have an axis, and
                        //  offers the key under the pointer instead.
                        showZoneMenu (row, table_.rows[(size_t) row].root, e.getScreenPosition());
                    }
                    return;
                }

                if (mapBand().contains (p) && mapPlot().contains (p))
                {
                    const auto hit = hitZoneAt (p);
                    if (hit.zone >= 0)
                    {
                        selectRow (hit.zone);
                        showZoneMenu (hit.zone, keyAt (p.x), e.getScreenPosition());
                    }
                }

                return;
            }

            if (tableBand().contains (p))
            {
                const int row = rowAt (p);
                if (row < 0)
                {
                    closeCellEditor (true);     // the pad is still "somewhere else"
                    return;
                }

                selectRow (row);

                //  The strip under the row is the range, as something you can take
                //  hold of - the third view of what the map's block and the
                //  keyboard's handle already draw, and the third place to drag it.
                //  Asked before the cells because it is a different question about
                //  the same row (where the range is, rather than which number is in
                //  a cell), and the two cannot overlap: a cell is kRowH tall from
                //  the row's top and the strip is the kStripH beneath it.
                const auto sh = stripAt (p);
                if (sh.part != Grab::none)
                {
                    // The promise the rest of the table makes: a field that is open
                    // is written rather than dropped.
                    closeCellEditor (true);

                    grab_ = sh.part;
                    grabZone_ = sh.zone;
                    dragging_ = true;

                    //  The ends as they were when the press landed, not as they are
                    //  now: sliding the range is a move, and a move needs the place
                    //  it started from. Taken here rather than read off the row
                    //  later for the same reason ZoneRangeBar takes them here.
                    const auto& r = table_.rows[(size_t) sh.zone];
                    stripStartNote_ = keyAt (p.x);
                    stripStartLow_  = r.lowKey;
                    stripStartHigh_ = r.highKey;

                    //  Which of the three the press meant, published rather than
                    //  left to be inferred from the range afterwards: a slide and
                    //  a resize can both leave a plausible-looking pair, and "was
                    //  that end grabbable" is precisely the fact a check on the
                    //  clipping rule has to read. Same reason the map publishes
                    //  blk= instead of letting a reader measure the picture.
                    publish (sh.part == Grab::stripWhole ? "strip-slide"
                             : sh.part == Grab::lowEdge  ? "strip-low"
                                                         : "strip-high");

                    repaint();
                    return;
                }

                const int col = columnAt (p);

                //  A press on one of a cell's spin arrows is a one-step edit and
                //  opens nothing: the point of the arrows is that a step does not
                //  need a field. It is asked before the field logic because the
                //  arrows sit inside the cell's rectangle, i.e. inside what would
                //  otherwise open the field.
                const int dir = spinDirAt (p, row, col);
                if (dir != 0)
                {
                    stepRowCell (row, col, dir);
                    return;
                }

                // The row is selected either way - that is what a press in the
                // table has always meant - and a number cell also opens its
                // field. Aiming at NAME, or at the pad outside the band, leaves
                // the field closed: that is the "just select" gesture.
                if (isEditableColumn (col))
                    openCellEditor (row, col);
                else
                    closeCellEditor (true);

                return;
            }

            if (mapBand().contains (p))
            {
                closeCellEditor (true);
                grabFromMap (p);
                return;
            }

            // The child keyboard handles its own clicks and glissandos.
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
                    const int k = keyAt (p.x);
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
                    const int k = keyAt (p.x);
                    r.highKey = juce::jlimit (r.lowKey, kMidiMax, k);
                    repaint();
                    break;
                }
                case Grab::rootInMap:
                    applyRootAt (p);
                    break;
                case Grab::stripWhole:
                {
                    auto& r = rowRef (grabZone_);

                    //  Slide, do not resize: the span is what it was when the press
                    //  landed, so the pair stops against the keyboard's ends rather
                    //  than one end overtaking the other. The same rule as the
                    //  handle on the keys (ZoneRangeBar's Edge::whole), written the
                    //  same way and for the same reason - the two are one gesture on
                    //  two views of one range, and a gesture you have to learn twice
                    //  is two gestures.
                    const int span = stripStartHigh_ - stripStartLow_;
                    const int lo = juce::jlimit (0, kMidiMax - span,
                                                 stripStartLow_ + (keyAt (p.x) - stripStartNote_));
                    r.lowKey = lo;
                    r.highKey = lo + span;
                    repaint();
                    break;
                }
                default:
                    break;
            }
            pushZoneToBar();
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

        // ------------------------------------------------------------------
        //  The wheel: the rows, and only the rows
        // ------------------------------------------------------------------
        //  It does not reach the keyboard. That band scrolls itself - its own
        //  arrows, plus MidiKeyboardComponent's own wheel handling - and a wheel
        //  that scrolled whichever of the two the pointer happened to be over
        //  would be two behaviours under one gesture. A press on the keyboard
        //  goes to the child component and never arrives here at all, so what
        //  this ever sees is the rows' wheel.
        //
        //  A whole row per notch rather than a smooth offset: the row is the
        //  unit the table is read in, and a smooth offset leaves a half-row at
        //  the top of the band, which is a row whose numbers are cut in half.
        void mouseWheelMove (const juce::MouseEvent& e,
                             const juce::MouseWheelDetails& wheel) override
        {
            juce::ignoreUnused (e);

            if (maxScroll() <= 0)
                return;

            // deltaY is the vertical wheel; a horizontal-only device (a trackpad
            // swipe) arrives as deltaX, and it means the same thing here.
            const float delta = wheel.deltaY != 0.0f ? wheel.deltaY : -wheel.deltaX;
            if (delta == 0.0f)
                return;

            const int before = scroll_;
            scroll_ = juce::jlimit (0, maxScroll(),
                                    scroll_ + (delta > 0.0f ? -rowPitch() : rowPitch()));

            if (scroll_ != before)
            {
                repaint();
                publish ("scroll");
            }
        }

        juce::String getTooltip() override
        {
            const auto pos = getMouseXYRelative();
            if (plusRect().contains (pos) && table_.count() < vital::Sample::kMaxZones)
                return "Add an empty zone. Existing keys keep playing until you load audio into it.";
            if (tableBand().contains (pos))
            {
                const int row = rowAt (pos);
                if (row >= 0 && row < table_.count() && ! table_.rows[(size_t) row].hasSample)
                    return "Empty zone. On shared keys, the last row with audio plays.";
                if (columnAt (pos) == kColGain)
                    return "Gain for this zone on played notes. Raw preview bypasses it.";
            }
            return {};
        }

        // The cursor is the cheapest possible documentation of the map's three
        // gestures, and the only one that needs no text: resize at an edge, a
        // crosshair where a root can be dragged.
        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();
            CursorKind want = CursorKind::normal;

            // The spin arrow under the pointer, if any: -1/-1/0 is "none", and
            // the three move together or not at all.
            int hRow = -1, hCol = -1, hDir = 0;

            // And the strip under it, which is a second hover state for the same
            // band: a body that slides has nothing drawn on it to say so, so the
            // highlight and the cursor are all the promise it has.
            Grab hStrip = Grab::none;
            int hStripRow = -1;

            // Only the map's three gestures need a cursor. The keyboard band is
            // a child component and sets its own - and it is the one band whose
            // cursor is already right, because a keyboard has been a keyboard
            // everywhere else for a century.
            TitleHot th = TitleHot::none;

            if (titleBand().contains (p))
            {
                //  The title bar's buttons are discs with nothing else to say
                //  they are pressable, so the enabled ones take the hand and
                //  light up (paintRoundButton). A disabled button says nothing:
                //  no hand, no highlight, exactly as it does nothing on click.
                if (! compact_ && closeRect().contains (p))
                    th = TitleHot::close;
                else if (plusRect().contains (p) && table_.count() < vital::Sample::kMaxZones)
                    th = TitleHot::plus;
                else if (minusRect().contains (p) && table_.count() > 1)
                    th = TitleHot::minus;
                else if (autoMapRect().contains (p) && ! zonesAreEven())
                    th = TitleHot::autoMap;

                if (th != TitleHot::none)
                    want = CursorKind::hand;
            }
            else if (mapBand().contains (p))
            {
                const auto hit = hitZoneAt (p);
                if (hit.zone >= 0)
                    want = hit.edge ? CursorKind::resize : CursorKind::cross;
            }
            else if (tableBand().contains (p))
            {
                // The table's gestures, advertised the same way: a hand over a
                // spin arrow, an I-beam over the cells that take a number, and
                // the plain cursor over NAME and AUDIO, which take nothing.
                //
                //  The strip is asked first, and it has to be: columnAt() reads
                //  only x, so a point on the strip is inside a column's rectangle
                //  horizontally and would otherwise be advertised as an I-beam over
                //  a field - the cursor promising an edit the press no longer
                //  makes. Nothing is lost by the ordering, because the two cannot
                //  both be true: the strip is below the cell, never over it.
                const auto sh = stripAt (p);

                if (sh.part != Grab::none)
                {
                    //  The map's own two cursors for the map's own two facts, so
                    //  the same gesture reads the same in both places: a resize
                    //  cursor on an end, a crosshair on the body you can drag whole.
                    want = (sh.part == Grab::stripWhole) ? CursorKind::cross
                                                         : CursorKind::resize;
                    hStrip = sh.part;
                    hStripRow = sh.zone;
                }
                else
                {
                    const int row = rowAt (p);
                    const int col = columnAt (p);

                    if (row >= 0 && isEditableColumn (col))
                    {
                        const int dir = spinDirAt (p, row, col);

                        if (dir != 0)
                        {
                            want = CursorKind::spin;
                            hRow = row;
                            hCol = col;
                            hDir = dir;
                        }
                        else
                        {
                            want = CursorKind::caret;
                        }
                    }
                }
            }

            //  The arrows light up where the mouse is, and only when the answer
            //  changes: the same "who is under the pointer" the cursor needs, and
            //  what makes a press on one predictable before it happens.
            if (hRow != hoverRow_ || hCol != hoverCol_ || hDir != hoverDir_
                || hStripRow != hoverStripRow_ || hStrip != hoverStrip_
                || th != titleHot_)
            {
                hoverRow_ = hRow;
                hoverCol_ = hCol;
                hoverDir_ = hDir;
                hoverStripRow_ = hStripRow;
                hoverStrip_ = hStrip;
                titleHot_ = th;
                repaint();
            }

            if (want != cursor_)
            {
                cursor_ = want;
                setMouseCursor (want == CursorKind::resize
                                    ? juce::MouseCursor::LeftRightResizeCursor
                                    : want == CursorKind::cross
                                          ? juce::MouseCursor::CrosshairCursor
                                          : want == CursorKind::caret
                                                ? juce::MouseCursor::IBeamCursor
                                                : want == CursorKind::spin
                                                    || want == CursorKind::hand
                                                      ? juce::MouseCursor::PointingHandCursor
                                                      : juce::MouseCursor::NormalCursor);
            }
        }

        // The arrows light only while the pointer is on them, so they have to go
        // out. Without this, moving off a cell sideways leaves it lit - the mouse
        // never reports another position inside this component, so nothing else
        // would ever clear it.
        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverRow_ < 0 && hoverCol_ < 0 && hoverDir_ == 0
                && hoverStripRow_ < 0 && hoverStrip_ == Grab::none
                && titleHot_ == TitleHot::none)
                return;

            hoverRow_ = -1;
            hoverCol_ = -1;
            hoverDir_ = 0;
            hoverStripRow_ = -1;
            hoverStrip_ = Grab::none;
            titleHot_ = TitleHot::none;
            repaint();
        }

    private:
        // The header edits the selected zone only. Keep numbers, never a Zone&
        // across writes: even one change publishes a replacement sample bank.
        class OffsetField final : public juce::Component, public juce::SettableTooltipClient
        {
        public:
            OffsetField (SampleZoneOverlay& owner, bool fine) : map_ (owner), fine_ (fine)
            {
                setComponentID (fine ? "zoneFine" : "zonePan");
                setName (fine ? "Zone fine tune" : "Zone pan offset");
                setWantsKeyboardFocus (true);
                setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            }

            ~OffsetField() override { finish(); }

            void refresh()
            {
                auto* s = map_.proc_.engine().getSample();
                const int row = s ? s->selectedZone() : -1;
                const int version = s ? s->getBankVersion() : -1;
                if (row != row_ || version != version_) finish();
                const bool loaded = s && row >= 0 && row < s->zoneCount() && s->zoneSampleLength (row) > 0;
                const bool enabled = loaded && (map_.fine_.writing() || map_.pan_.writing() || ! map_.proc_.moduleEditBusy());
                if (row == row_ && version == version_ && enabled == isEnabled() && loaded == loaded_) return;
                row_ = row;
                version_ = version;
                loaded_ = loaded;
                value_ = loaded ? (fine_ ? s->zone (row).fine_tune_cents : s->zone (row).pan_offset * 100.f) : 0.f;
                setEnabled (enabled);
                setMouseCursor (enabled ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
                setTooltip (! loaded ? "Load audio into this zone first."
                           : ! enabled ? "Finish the current edit first."
                           : fine_ ? "Zone tuning in cents, added to Tune. Drag vertically or use Left/Right. Double-click to reset. Play a key to hear it."
                                   : "Zone pan offset, added to Pan. Drag vertically or use Left/Right. Double-click to reset. Play a key to hear it.");
                repaint();
            }

            bool writing() const { return writing_; }

            void finish()
            {
                armed_ = false;
                if (writing_)
                {
                    writing_ = false;
                    map_.proc_.endUndoGesture();
                }
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                if (! e.mods.isLeftButtonDown() || e.mods.isPopupMenu() || ! valid()) return;
                armed_ = true;
                start_ = value_;
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (! armed_) return;
                if (! valid()) { finish(); map_.resync (true); return; }
                const int dy = e.getDistanceFromDragStartY();
                if (! writing_ && std::abs (dy) < 2) return;
                const float target = juce::jlimit (-100.f, 100.f, start_ - (float) dy);
                if (target == value_) return;
                if (! writing_)
                {
                    map_.proc_.beginSampleGesture();
                    writing_ = true;
                }
                auto* s = map_.proc_.engine().getSample();
                if (! valid() || ! s->setZoneOffsets (row_, fine_ ? target : s->zone (row_).fine_tune_cents,
                                                     fine_ ? s->zone (row_).pan_offset : target / 100.f))
                {
                    finish();
                    map_.resync (true);
                    return;
                }
                // The rest of the map can follow at its normal 12 Hz. Avoid
                // rebuilding every row on each pixel of an offset drag.
                version_ = s->getBankVersion();
                value_ = target;
                repaint();
            }

            void mouseUp (const juce::MouseEvent& e) override
            {
                // JUCE sends mouseDoubleClick *after* mouseUp. Check the
                // original press before a resync can retarget the reset.
                const bool reset = armed_ && ! writing_ && e.getNumberOfClicks() == 2 && valid();
                finish();
                if (reset) commit (0);
                else map_.resync (false);
            }
            bool keyPressed (const juce::KeyPress& key) override
            {
                if (writing_ || ! isEnabled()) return false;
                if (key == juce::KeyPress::leftKey)  { commit (value_ - 1); return true; }
                if (key == juce::KeyPress::rightKey) { commit (value_ + 1); return true; }
                return false;
            }

            void mouseEnter (const juce::MouseEvent&) override { repaint(); }
            void mouseExit (const juce::MouseEvent&) override { repaint(); }
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { finish(); repaint(); }
            void visibilityChanged() override { if (! isShowing()) finish(); }
            void enablementChanged() override { if (! isEnabled()) finish(); repaint(); }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope scope (*this);
                const bool hot = isEnabled() && (isMouseOverOrDragging() || hasKeyboardFocus (false));
                const auto box = getLocalBounds().toFloat().reduced (.5f);
                g.setColour (kWidgetBg.withAlpha (isEnabled() ? 1.f : .45f));
                g.fillRoundedRectangle (box, 3);
                g.setColour (hot ? juce::Colour (kAccentOsc.base) : kBodyText.withAlpha (isEnabled() ? .35f : .18f));
                g.drawRoundedRectangle (box, 3, 1);
                auto text = getLocalBounds().reduced (5, 0);
                g.setFont (valueFont (10.f));
                g.setColour (isEnabled() ? juce::Colour (kBodyText) : juce::Colour (kOffText));
                g.drawText (fine_ ? "FINE" : "PAN", text.removeFromLeft (fine_ ? 26 : 23), juce::Justification::centredLeft);
                const int n = juce::roundToInt (value_);
                const auto v = fine_ ? (n > 0 ? "+" : "") + juce::String (n) + " ct"
                                     : n == 0 ? juce::String ("C") : (n < 0 ? "L " : "R ") + juce::String (std::abs (n));
                g.setFont (valueFont (11.5f));
                g.setColour (isEnabled() ? juce::Colour (kAccentOsc.base) : juce::Colour (kOffText));
                g.drawText (loaded_ ? v : "-", text, juce::Justification::centredRight, false);
            }

        private:
            bool valid() const
            {
                auto* s = map_.proc_.engine().getSample();
                return isEnabled() && loaded_ && s && row_ == map_.table_.selected && row_ == s->selectedZone()
                    && version_ == s->getBankVersion() && (writing_ || ! map_.proc_.moduleEditBusy());
            }

            void commit (float target)
            {
                if (valid())
                {
                    auto* s = map_.proc_.engine().getSample();
                    erra_sample::commitOffsets (map_.proc_, row_, version_, fine_ ? target : s->zone (row_).fine_tune_cents,
                                               fine_ ? s->zone (row_).pan_offset : target / 100.f);
                }
                map_.resync (false);
            }

            SampleZoneOverlay& map_;
            const bool fine_;
            int row_ = -1, version_ = -1;
            float value_ = 0, start_ = 0;
            bool loaded_ = false, armed_ = false, writing_ = false;
        };

        // Keep the root and key range together at the right. Only the zone
        // name truncates when space is tight; no table rows are sacrificed.
        juce::Rectangle<int> offsetArea() const
        {
            auto info = titleBand().withRight (autoMapRect().getX()).reduced (kPad + 3, 0);
            if (! compact_ || info.getWidth() < 222) return {};
            if (info.getWidth() >= 368) info.removeFromRight (145);
            return info.removeFromRight (160).reduced (0, 3);
        }

        // ------------------------------------------------------------------
        //  Constants
        // ------------------------------------------------------------------
        static constexpr int kTitleH    = 26;
        static constexpr int kBandLabelH = 15;

        //  The keyboard's height when this table is the SAMPLE page's picture
        //  rather than a sheet over the window. Deliberately not
        //  osui::metrics::kKeyboardHeight (76): that one is the piano under the
        //  pages, and this is a strip under a table in a rectangle 217px tall
        //  where the rows have to live too. 46 is measured rather than chosen -
        //  it is about the smallest height at which juce::MidiKeyboardComponent
        //  still puts a note name on a key, and below it the band degrades into
        //  a black and white pattern that no longer says which key it is.
        static constexpr int kCompactKeysH = 51;
        static constexpr int kScaleH = 12;
        //  The one band compact keeps, because its buttons are not captions.
        //  24 fits the same 18px discs the sheet draws (26 wide, reduced by 3
        //  each side) with 3px to spare, and costs the table 24px of height -
        //  one row at kPitch - only when the table is already full.
        static constexpr int kCompactTitleH = 24;
        static constexpr int kPad       = 6;
        //  Section 4.4's third decision, as a number: past this many zones the
        //  map is at its floor and the table has the rest of the height.
        static constexpr int kDenseZones = 16;
        static constexpr int kDenseMapH  = 64;
        static constexpr int kRowH      = 17;   // a row's numbers
        static constexpr int kStripH    = 14;   // its range strip, under the numbers
        static constexpr int kPitch     = kRowH + kStripH;
        static constexpr int kHeadH     = 16;
        static constexpr int kMidiMax   = 127;
        // Middle C, and the engine's own default root (kMidiTrackCenter). Named
        // here because the even layout needs it: a single zone's range centre is
        // 63, and auto-mapping a one-zone table onto 63 would drop the sample
        // three semitones - see evenSpan().
        static constexpr int kMidiCentre = 60;

        // The AUTO button is the one title-bar button that is not a square: it
        // carries a word, because the action has no glyph. Wide enough for five
        // characters at the 10pt the band uses.
        static constexpr int kAutoMapW  = 50;
        static constexpr float kEdgePx  = 7.0f;   // how close to an edge counts as it
        // The up/down arrows in a number cell, and the width they own. A cell
        // narrower than this plus a couple of digits has no room for both, and
        // spinRect() answers empty there rather than drawing over the number.
        static constexpr int kSpinW     = 16;

        // The strip's groove, and the handle at each end of the bar inside it.
        // The inset is what paintStrip has always drawn with; the handle is wide
        // enough to hit without aiming and narrow enough that a range of a few
        // keys still has a body between its two handles to slide.
        static constexpr int kStripInset = 3;
        static constexpr int kStripGripW = 9;

        // tableColumns()' index of each column, named rather than written as a
        // literal in the several places that care which column a point fell in.
        static constexpr int kColName  = 0;
        static constexpr int kColRoot  = 1;
        static constexpr int kColLow   = 2;
        static constexpr int kColHigh  = 3;
        static constexpr int kColGain  = 4;
        static constexpr int kColAudio = 5;

        // The gain a cell can be typed or stepped to. The floor is the table's
        // own - below it the column has nothing left to show - and the ceiling is
        // the engine's: Zone::gain is documented as linear 0..2, which is +6dB.
        static constexpr float kGainCeilDb = 6.0f;

        struct RowGrab
        {
            int zone = -1;      // which row the drag is on
            bool edge = false;  // true: an edge (range), false: the middle (root)
        };

        //  Where a range can be taken hold of, and how. The map has two - an edge
        //  and its middle, where the root goes. The table's strip adds the third
        //  the keyboard's handle already has: both ends and the body between
        //  them, which slides the range instead of resizing it.
        //
        //  The two ends are not new kinds, and that is the point: a range's low
        //  end is one thing, whether it is dragged on the map, on the keys, or
        //  under a row of numbers - so all three write it through the same
        //  commitRow branch, and cannot come to mean different things. Only the
        //  slide is new, because it is the one gesture the map does not have.
        enum class Grab { none, lowEdge, highEdge, rootInMap, stripWhole };

        //  What a press on a strip would begin: which row, and which of the three
        //  gestures - or Grab::none, which is a press on the groove rather than on
        //  the bar inside it.
        struct StripHit
        {
            int zone = -1;
            Grab part = Grab::none;
        };

        // The map's two gestures need two cursors, the table's field a third,
        // and a spin arrow a fourth: same reason as the map's - a cursor is
        // documentation that costs no text.
        enum class CursorKind { normal, resize, cross, caret, spin, hand };
        enum class TitleHot { none, close, plus, minus, autoMap };

        static bool isEditableColumn (int col)
        {
            return col == kColRoot || col == kColLow || col == kColHigh || col == kColGain;
        }

        // ------------------------------------------------------------------
        //  Model
        // ------------------------------------------------------------------
        void resync (bool force)
        {
            fine_.refresh();
            pan_.refresh();
            auto* s = proc_.engine().getSample();
            if (s == nullptr)
            {
                if (! table_.empty())
                {
                    table_ = {};
                    bankVersion_ = -1;
                    pushZoneToBar();      // no table, no range: the bar goes away
                    repaint();
                }
                return;
            }

            const int bv = s->getBankVersion();
            const int sel = s->selectedZone();

            if (! force && bv == bankVersion_ && sel == table_.selected)
                return;

            // A field on a cell belongs to the table it was opened on. If the
            // table was replaced by something else in the meantime, the field's
            // row index is not a stale copy to refresh - removeZone shifts every
            // row below the one it drops, so the index may name a different zone
            // entirely - and the field goes away rather than being re-aimed at
            // whatever now sits in that row. (This is the second line behind the
            // setters' own bounds guard, and the only one that can see a *moved*
            // row rather than a missing one.)
            if (editRow_ >= 0 && bv != editBank_)
                closeCellEditor (false);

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

            // The range handle is a second view of the same row, so it is refreshed
            // on the same sync that refreshes everything else - a preset load, a
            // table edit made elsewhere and a click on a row all arrive here.
            pushZoneToBar();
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

            //  The window's own position, republished whenever it changes, and
            //  the reason a probe waits for a line rather than for a resize.
            //  Two moments need it. The first is the first tick after the
            //  window is on the desktop, which is the first moment publish()
            //  has an origin at all - the layout that publishes the table runs
            //  during construction, always before this, so without this line
            //  a test has no geometry until it has already clicked something.
            //  The second is a move: ErraSynthAudioProcessorEditor::resized()
            //  re-asserts the design size once the peer is up, which moves the
            //  window, and an origin published one tick earlier would then be
            //  stale by exactly the distance moved. Each line carries a whole
            //  set of rectangles, so a reader that takes the newest placed line
            //  gets one that was true when it was written.
            if (getPeer() != nullptr)
            {
                const auto frame = getScreenBounds().getTopLeft();

                if (! haveFrame_ || frame != lastFrame_)
                {
                    haveFrame_ = true;
                    lastFrame_ = frame;
                    publish ("placed");
                }
            }

            resync (false);
        }

        void selectRow (int index)
        {
            if (index < 0 || index >= table_.count())
                return;

            if (auto* s = proc_.engine().getSample())
                s->selectZone (index);

            table_.selected = index;
            fine_.refresh();
            pan_.refresh();
            // The band is a window on 128 keys, so a row whose zone is off the
            // visible octaves has to bring it back - otherwise selecting row 4
            // in the table leaves a keyboard showing row 1's root and no sign of
            // why.
            ensureZoneVisible (index);
            //  The table scrolls too, and for the same reason: a row selected
            //  with the arrow keys, or by a preset load, has to come into view
            //  or the table reads as if it had lost the selection.
            ensureRowVisible (index);
            // No resync() here: the row is already this object's, and the engine's
            // copy only says which zone the *interface* is looking at. But the
            // handle is a view of this row, so it moves with it on the same click
            // rather than on the next 12Hz tick.
            pushZoneToBar();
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
            // where it does not take over any keys until audio is loaded.
            int lo = 0, hi = kMidiMax;
            freeRange (12, lo, hi);

            vital::Sample::Zone z;
            z.name     = "Zone " + std::to_string (s->zoneCount() + 1);
            z.low_key  = lo;
            z.high_key = hi;
            z.root     = (lo + hi) / 2;
            z.gain     = 1.0f;

            if (proc_.moduleEditBusy()) return;
            erra_sample::ZoneEdit change (proc_);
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

        //  The two gestures a row has no room for as a click: split it, or
        //  delete it. A menu rather than two more buttons, because both are
        //  one-way and a 17px row has no space for a target that must be aimed
        //  at. The heading is the row's own name so the menu cannot be opened on
        //  one row and read as another.
        void showZoneMenu (int row, int cutKey, juce::Point<int> screenAt)
        {
            if (row < 0 || row >= table_.count())
                return;

            const auto& r = table_.rows[(size_t) row];

            //  A cut has to leave both halves with keys, so the same bounds
            //  Sample::splitZone refuses on are what enable the item - asked
            //  here as well rather than left to the engine, because a menu item
            //  that silently does nothing reads as a broken button.
            const bool cutInside = cutKey > r.lowKey && cutKey <= r.highKey;
            const bool canSplit = cutInside
                                  && table_.count() < vital::Sample::kMaxZones;
            const bool canDelete = table_.count() > 1;

            //  The label names the key, because the map's cut is wherever the
            //  pointer happened to be: "Split here" would leave the user guessing
            //  which key that was the moment the menu covers the map.
            const juce::String splitLabel = canSplit
                ? juce::String ("Split at ") + noteLabel (cutKey)
                : juce::String ("Split needs a key inside the range");

            juce::PopupMenu m;
            m.addSectionHeader (r.name.isEmpty() ? juce::String ("Z") + juce::String (row + 1)
                                                 : juce::String (r.name));
            m.addItem (1, splitLabel, canSplit);
            m.addSeparator();
            m.addItem (2, "Delete zone", canDelete);

            //  Published, because a menu is a top-level window a screenshot of
            //  this component never contains - the only way a test can say the
            //  menu opened on the row it meant, with the items it meant enabled,
            //  is a line. Same reason the map publishes blk= rather than letting
            //  a reader measure the picture.
            const std::string trace = "menu row=" + std::to_string (row)
                                      + " cut=" + std::to_string (cutKey)
                                      + (canSplit ? " split=on" : " split=off")
                                      + (canDelete ? " delete=on" : " delete=off");
            publish (trace.c_str());

            //  Async, so this object can be destroyed while the menu is up - a
            //  preset load or a close would do it. SafePointer rather than
            //  `this` for that reason, not for style.
            juce::Component::SafePointer<SampleZoneOverlay> safe (this);
            //  At the click. This overlay covers the whole sample area, so an
            //  anchor on the overlay put the menu in its top-left corner - the
            //  far side of the map from the row that was right-clicked.
            osui::menu::showAt (m, *this, screenAt,
                                [safe, row, cutKey, bank = bankVersion_] (int result)
                                {
                                    if (! safe || safe->proc_.moduleEditBusy()) return;
                                    auto* sample = safe->proc_.engine().getSample();
                                    if (! sample || sample->getBankVersion() != bank) return;

                                    if (result == 1)
                                        safe->splitZoneAt (row, cutKey);
                                    else if (result == 2)
                                    {
                                        safe->selectRow (row);
                                        safe->removeSelectedZone();
                                    }
                                });
        }

        //  Split, from the menu. The half that needs the PCM is the engine's
        //  (Sample::splitZone shares the buffer instead of copying it), so what
        //  is left here is naming: two rows with one name is a table you cannot
        //  read, and "Zone 7" would suggest a blank row rather than the other
        //  half of this sample.
        void splitZoneAt (int row, int cutKey)
        {
            auto* s = proc_.engine().getSample();
            if (s == nullptr || row < 0 || row >= table_.count())
                return;

            const juce::String base = table_.rows[(size_t) row].name.isEmpty()
                                          ? juce::String ("Z") + juce::String (row + 1)
                                          : juce::String (table_.rows[(size_t) row].name);

            //  The snapshot is read before the table grows - after the call,
            //  `row` still names the left half but table_ does not know that yet.
            if (proc_.moduleEditBusy() || row >= s->zoneCount() || s->zoneCount() >= vital::Sample::kMaxZones
                || cutKey <= s->zone (row).low_key || cutKey > s->zone (row).high_key)
                return;
            erra_sample::ZoneEdit change (proc_);
            const int made = s->splitZone (row, cutKey);
            if (made < 0)
            {
                publish ("split-refused");
                return;
            }

            s->setZoneName (made, (base + " b").toStdString());

            resync (true);
            publish ("split");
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

            if (proc_.moduleEditBusy() || s->getBankVersion() != bankVersion_) return;
            erra_sample::ZoneEdit change (proc_);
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

            if (proc_.moduleEditBusy() || s->getBankVersion() != bankVersion_ || z >= s->zoneCount())
            {
                resync (true);
                return;
            }
            const bool range = kind == Grab::lowEdge || kind == Grab::highEdge || kind == Grab::stripWhole;
            if (range ? (s->zone (z).low_key == r.lowKey && s->zone (z).high_key == r.highKey)
                      : (kind != Grab::rootInMap || s->zone (z).root == r.root))
                return;

            erra_sample::ZoneEdit change (proc_);
            if (range) s->setZoneRange (z, r.lowKey, r.highKey);
            else       s->setZoneRoot (z, r.root);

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

            auto& r = rowRef (grabZone_);
            r.root = keyAt (p.x);
            repaint();
        }

        // NeuKeyboard forwards the actual note to JUCE after this callback.
        // Keep the single-zone root shortcut. Playing a kit must leave every
        // root and the user's edit selection untouched, even if the bank was
        // replaced between two ticks of the overlay's refresh timer.
        void setRootFromKey (int note)
        {
            if (table_.count() != 1 || table_.selected != 0)
                return;

            auto* s = proc_.engine().getSample();
            if (s == nullptr || s->zoneCount() != 1 || s->getBankVersion() != bankVersion_)
                return;

            note = juce::jlimit (0, kMidiMax, note);

            if (table_.rows[(size_t) table_.selected].root == note)
                return;                 // a glissando that comes back to where it started

            if (proc_.moduleEditBusy()) return;
            erra_sample::ZoneEdit change (proc_);
            s->setZoneRoot (table_.selected, note);
            resync (true);
            publish ("root-keys");
        }

        // ------------------------------------------------------------------
        //  The table's cells (M2c)
        // ------------------------------------------------------------------
        //  A field sits on one cell at a time, and there are three ways out:
        //  Enter writes, Escape throws the text away, and clicking anywhere else
        //  writes - a field that silently dropped what was typed when the user
        //  moved on would be the one place in this overlay where moving the mouse
        //  loses data.
        //
        //  One click opens a cell rather than "select the row, then click the
        //  cell". Nothing is written unless something is typed or stepped into
        //  it, so opening costs nothing, and the two-click version taxes the
        //  common case. Aiming at the NAME cell - or at the pad beside the band -
        //  is how you ask for "just select this row", which is why columnAt()
        //  answers -1 there instead of picking the nearest column.
        void openCellEditor (int row, int col)
        {
            if (! isEditableColumn (col) || row < 0 || row >= table_.count())
                return;

            auto* s = proc_.engine().getSample();
            if (s == nullptr)
                return;

            //  A field cannot be on two cells, so an open one is written and
            //  then *moved* - never closed and reopened.
            //
            //  The difference is not tidiness. There is one field object, so
            //  moving between cells means hiding and showing the same widget,
            //  and hiding a focused widget is what makes JUCE report a focus
            //  loss - asynchronously. The report then arrives after the lines
            //  below have re-aimed the field at the new cell, so onFocusLost
            //  commits a cell nobody touched and takes the field away with it.
            //  Measured, once in three runs, and it cost a zone: with the field
            //  gone, the '-' typed next reached the overlay, where '-' means
            //  remove. Writing first also keeps the promise the header makes -
            //  clicking another cell does not lose what was typed.
            if (editRow_ >= 0)
            {
                const int prevRow = editRow_;
                const int prevCol = editCol_;
                editRow_ = -1;
                editCol_ = -1;
                writeCell (prevRow, prevCol, edit_.getText());
            }

            editBank_ = s->getBankVersion();
            editRow_  = row;
            editCol_  = col;

            edit_.setText (cellText (table_.rows[(size_t) row], col),
                           juce::dontSendNotification);
            edit_.setBounds (cellBounds (row, col).reduced (1));
            edit_.setVisible (true);
            edit_.grabKeyboardFocus();
            edit_.selectAll();
            repaint();
            publish ("cell-open");
        }

        //  The clamp-and-set half of a cell write: one body, so a typed value, a
        //  stepped one and a spin arrow all land as the same write - same
        //  setters, same "never inverted" rule for a range, same dB-to-linear
        //  conversion for a gain. Returns true only when the engine was
        //  actually told; a value already equal writes nothing, rather than a
        //  republish the table would have to read back to learn "unchanged".
        //
        //  No bank guard here, because the guard belongs to the field: a row
        //  index means a zone only in the table it was opened against. A caller
        //  that reads its row out of the snapshot on this tick has nothing to
        //  guard against.
        bool applyCell (int row, int col, const juce::String& text)
        {
            auto* s = proc_.engine().getSample();
            if (s == nullptr || row < 0 || row >= table_.count())
                return false;

            if (proc_.moduleEditBusy() || s->getBankVersion() != bankVersion_ || row >= s->zoneCount())
                return false;
            const sampleedit::ZoneRow& r = table_.rows[(size_t) row];
            bool wrote = false;

            switch (col)
            {
                case kColRoot:
                case kColLow:
                case kColHigh:
                {
                    int key = 0;
                    if (! noteFromText (text, key))
                        return false;           // a typo is not C-2

                    key = juce::jlimit (0, kMidiMax, key);

                    if (col == kColRoot)
                    {
                        wrote = (key != r.root);
if (wrote)
                        {
                            erra_sample::ZoneEdit change (proc_);
                            s->setZoneRoot (row, key);
                        }
                    }
                    else
                    {
                        // One engine call for both columns, because a range is a
                        // pair there and setZoneRange is where "never inverted"
                        // already lives for the map's two edge drags.
                        const int lo = col == kColLow  ? juce::jmin (key, r.highKey) : r.lowKey;
                        const int hi = col == kColHigh ? juce::jmax (key, r.lowKey)  : r.highKey;
                        wrote = (lo != r.lowKey || hi != r.highKey);
if (wrote)
                        {
                            erra_sample::ZoneEdit change (proc_);
                            s->setZoneRange (row, lo, hi);
                        }
                    }
                    break;
                }

                case kColGain:
                {
                    const float db = juce::jlimit ((float) sampleedit::kMinDb, kGainCeilDb,
                                                   (float) text.getDoubleValue());
                    //  Compared in dB. The two gains in play are not the same
                    //  unit - ZoneRow::gain is what the column draws (dB) and
                    //  Zone::gain is linear - and comparing one against the
                    //  other made every commit of a gain cell look like a
                    //  change: unity reads 0.0 against a linear 1.0, so a click
                    //  that opened a cell and left it alone wrote the same
                    //  number back, bumped the bank version and published a
                    //  write. The tolerance is half of the digit the field
                    //  shows, so typing back what is on screen is not a write
                    //  while half a dB - what an arrow key steps by - is.
                    wrote = (std::abs (db - r.gain) > 0.05f);
if (wrote)
                    {
                        erra_sample::ZoneEdit change (proc_);
                        s->setZoneGain (row, juce::Decibels::decibelsToGain (db));
                    }
                    break;
                }

                default:
                    break;
            }

            return wrote;
        }

        // The field's write: the guard, then the body every writer shares.
        bool writeCell (int row, int col, const juce::String& text)
        {
            auto* s = proc_.engine().getSample();
            if (s == nullptr || row < 0 || row >= table_.count())
                return false;

            // The field's row index names a zone only in the table it was opened
            // on. Anything else that replaced the table in the meantime - the `-`
            // button, a preset load, the sample page - leaves the index pointing
            // at a row it was never about (removeZone shifts every row below the
            // one it drops), so the write is dropped rather than aimed at a guess.
            if (s->getBankVersion() != editBank_)
            {
                closeCellEditor (false);
                return false;
            }

            if (! applyCell (row, col, text))
                return false;

            // Re-armed before the resync, and that order matters: a step writes
            // immediately, so the version this field is holding is stale the
            // moment the setter returns - and the resync below is where a stale
            // field gets closed.
            editBank_ = s->getBankVersion();
            resync (true);
            publish ("cell-write");
            return true;
        }

        //  Up/down in an open field step the number, instead of moving a caret
        //  that has one line to move across.
        //
        //  A step writes immediately, the way a key on the band does
        //  (setRootFromKey) and unlike the map's drags: it is not a gesture with
        //  a beginning and an end to wait for. Hearing the gain move as it steps
        //  is most of the reason the column is editable at all.
        void stepCell (int dir)
        {
            if (editRow_ < 0 || editCol_ < 0)
                return;

            const juce::String text = steppedText (editRow_, editCol_, edit_.getText(), dir);

            edit_.setText (text, juce::dontSendNotification);
            edit_.selectAll();
            writeCell (editRow_, editCol_, text);
        }

        //  The one way a step is spelled, shared by the field's arrow keys and by
        //  the spin arrows drawn on the cells. `from` is what to step from, so
        //  the two callers can read it where it actually is - the field's own
        //  contents, or the table's value when an arrow is pressed with no field
        //  open. A key cell steps by a key, a gain cell by half a dB, and a step
        //  of a note name leaves another note name - not a number, which the
        //  next parse would read as C-2.
        juce::String steppedText (int row, int col, const juce::String& from, int dir) const
        {
            if (row < 0 || row >= table_.count())
                return from;

            if (col == kColGain)
                return juce::String (juce::jlimit ((float) sampleedit::kMinDb, kGainCeilDb,
                                                   (float) from.getDoubleValue() + dir * 0.5f), 1);

            int key = 0;
            if (! noteFromText (from, key))
                key = cellKeyOf (table_.rows[(size_t) row], col);   // unreadable: step from what is there

            return noteLabel (juce::jlimit (0, kMidiMax, key + dir));
        }

        //  A spin arrow on a cell: the same step, reached without a field.
        //
        //  The arrows are drawn on every editable cell, so they cannot depend on
        //  a field being open on that one - and a field for a one-step edit is a
        //  keyboard you have to summon. One press is one write, the same one the
        //  field's own up/down makes.
        bool stepRowCell (int row, int col, int dir)
        {
            if (row < 0 || row >= table_.count() || ! isEditableColumn (col))
                return false;

            //  A field already on this cell steps itself: same body, same clamps,
            //  and it stays open because that is where the user is looking.
            if (editRow_ == row && editCol_ == col)
            {
                stepCell (dir);
                return true;
            }

            //  Anything else must be written first. This next write bumps the
            //  bank version, and a field armed against the old one would be
            //  closed unwritten by writeCell's guard - i.e. a typed value lost
            //  by pressing an arrow on another row.
            closeCellEditor (true);

            const auto& r = table_.rows[(size_t) row];
            const juce::String from = (col == kColGain) ? juce::String (r.gain, 1)
                                                        : cellText (r, col);

            if (! applyCell (row, col, steppedText (row, col, from, dir)))
                return false;

            resync (true);
            publish ("cell-step");
            return true;
        }

        // Enter, focus loss, or anything that takes the field's place.
        void commitCellEditor() { closeCellEditor (true); }

        // The one way out. `commit` separates "write what is in it" (Enter, focus
        // loss, a click somewhere else) from "throw it away" (Escape).
        void closeCellEditor (bool commit)
        {
            if (editRow_ < 0)
                return;

            const int row = editRow_;
            const int col = editCol_;

            // Cleared first: hiding a focused field makes it lose focus, and that
            // arrives back here as a second commit unless this is already -1.
            editRow_ = -1;
            editCol_ = -1;

            if (commit)
                writeCell (row, col, edit_.getText());

            editBank_ = -1;
            edit_.setVisible (false);
            repaint();
        }

        // The field's keys, through a KeyListener rather than through this
        // class's own keyPressed: while a field has focus it is the one that gets
        // the keys, which is exactly what should happen. Only up and down are
        // taken from the text caret. Digits, a minus, a decimal point, backspace
        // and Home are what a field is for, and TextEditor already does them
        // better than a hand-rolled caret would.
        bool keyPressed (const juce::KeyPress& key, juce::Component*) override
        {
            if (editRow_ < 0)
                return false;

            if (key.getKeyCode() == juce::KeyPress::upKey)   { stepCell (1);  return true; }
            if (key.getKeyCode() == juce::KeyPress::downKey) { stepCell (-1); return true; }
            return false;
        }

        // Where a note sits inside the keyboard component is zonebar::keyX() in
        // ZoneRangeBar.h - the same function the range handle is positioned with
        // and, since the map became a window onto the band, the same one the map
        // draws with (mapKeyX, below). That is the point of it living there
        // rather than here: three things are drawn against this axis, so all
        // three have to agree about where a key is down to the pixel, and one
        // function cannot disagree with itself.

        // The component scrolls itself and the map and the range bar are drawn
        // from where its keys are, so a scroll has to repaint both. It is a
        // child component too, which is why this repaints rather than calling
        // bar_.repaint() - the bar is inside the rectangle being invalidated
        // either way.
        //
        // It re-publishes as well, and that is not decoration: the map's
        // geometry now moves with the keyboard, so a reader that took the last
        // line before a scroll would be holding rectangles for a window that no
        // longer exists. ChangeBroadcaster coalesces, so a held-down arrow
        // still produces a handful of lines rather than one per key.
        void changeListenerCallback (juce::ChangeBroadcaster*) override
        {
            repaint();
            publish ("scrolled");
        }

        // Bring a zone's range into the octaves the keyboard is showing. Called
        // when the selection moves: the band is about 47 whites wide out of 75,
        // so without this a row selected in the table can be a zone whose root
        // nobody can see - and the band reads as broken rather than as scrolled.
        void ensureZoneVisible (int index)
        {
            if (index < 0 || index >= table_.count())
                return;

            if (keyboard_.getWidth() <= 1)
                return;

            //  The compact band fits the whole keyboard (layoutKeyboard), so
            //  every range is already on it and there is nowhere to scroll to.
            //  Scrolling here anyway would push the low keys off the left for a
            //  zone whose high end is off the right, which cannot happen when
            //  both ends are on screen - and it would be this function fighting
            //  the layout for the one number they both mean to own.
            if (compact_)
                return;

            const auto& r = table_.rows[(size_t) index];

            // Keyboard coordinates, which is what zonebar::keyX answers in - the
            // band's own left edge is 0, not the overlay's.
            const auto x0 = zonebar::keyX (keyboard_, r.lowKey, zonebar::KeyEdge::left);
            const auto x1 = zonebar::keyX (keyboard_, juce::jmin (kMidiMax, r.highKey + 1),
                                           zonebar::KeyEdge::left);

            // Both edges, not just the low one: a zone whose low key is on
            // screen and whose high key is not is a zone you are being shown the
            // wrong half of.
            if (x0 >= 0.0f && x1 <= (float) keyboard_.getWidth())
                return;

            // How much fits, in semitones. From the components' own numbers
            // rather than a constant, so a change of key width does not leave
            // this scrolling to a distance it made up.
            const float usable = (float) keyboard_.getWidth()
                               - 2.0f * (float) juce::jmin (keyboard_.getScrollButtonWidth(),
                                                            keyboard_.getWidth() / 2);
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

        // ------------------------------------------------------------------
        //  One axis for the map and the keyboard
        // ------------------------------------------------------------------
        //  The map is a window onto the keyboard band: the x a key has here is
        //  the x the keyboard itself gives that key, moved from the keyboard
        //  band's origin to the map's. That is the whole of the conversion, and
        //  it is deliberately not an arithmetic of its own. What was here
        //  before - key / 128 across the plot's width - was a second opinion
        //  about where a key is, and it parted company with the keys the day
        //  this band started hosting a keyboard (8.19px per semitone up here,
        //  13.42 down there) and then walked off the page entirely the first
        //  time a scroll arrow was pressed, because a scroll moves one axis and
        //  not the other. ZoneRangeBar.h:30 already had this written down for
        //  the range handle; this is the map learning the same lesson.
        //
        //  Both bands are inset by kPad today, so the keyboard starts at the same
        //  x as the map's plot - which is why the same key lands on the same
        //  pixel in both. The shift is still written as the keyboard's own
        //  position rather than as zero, because zero is a fact about today's
        //  insets and this has to keep holding on the day one of them changes.
        //  The keyboard's scroll buttons live inside its own width, so the map
        //  shows them as the gap they are: a window onto the keyboard includes
        //  the part of the keyboard that is a scroll arrow.
        //
        //  Overlay-local x, not screen: zoneBlock pairs this with mapPlot()'s y,
        //  and paint() draws in this component's own coordinates.
        float mapKeyX (int note, zonebar::KeyEdge edge) const
        {
            return zonebar::keyX (keyboard_, note, edge) + (float) keyboard_.getX();
        }

        // The inverse, asked of the same function so that it cannot disagree
        // with the drawing. Key centres rise with the note, so this is a binary
        // search for the last key whose centre is at or left of x - and no
        // clamp beyond [0, 127], because the map's leftmost pixel is the
        // keyboard's leftmost pixel and the honest answer there is the key
        // hanging off that edge, not the first whole one.
        int keyAt (int x) const
        {
            if (keyboard_.getWidth() <= 1)
                return 0;

            int lo = 0, hi = kMidiMax;
            while (lo < hi)
            {
                const int mid = (lo + hi + 1) / 2;
                if (mapKeyX (mid, zonebar::KeyEdge::centre) <= (float) x)
                    lo = mid;
                else
                    hi = mid - 1;
            }
            return lo;
        }

        // ------------------------------------------------------------------
        //  The strip under a row, as geometry
        // ------------------------------------------------------------------
        //  A row's strip is the range drawn a third time - the map's block above
        //  and the handle on the keys below are the other two, and all three go
        //  through mapKeyX(). This is the arithmetic that lets a press take hold
        //  of it, and paintStrip draws from it, so the bar a press can grab is
        //  the bar that was drawn. A strip drawn from one set of numbers and hit
        //  tested from another is the failure this file keeps naming.
        //
        //  Overlay-local x, like mapKeyX and zoneBlock.

        // ------------------------------------------------------------------
        //  Rows, and how far down them we are
        // ------------------------------------------------------------------
        //  The table shows as many rows as the band has room for, and scrolls
        //  for the rest. Before this it simply stopped: paintTable's loop broke
        //  at the first row that would not fit and rowAt() made the same test,
        //  so every row past the bottom was neither drawn nor pressable - while
        //  the + button goes on adding zones up to kMaxZones. Reachable at four
        //  zones in the page-sized rectangle this now lives in, which is what
        //  turned a latent bug into a visible one.

        //  How many pixels of rows the band can show: the band, minus its header.
        bool wide() const { return compact_ && getWidth() >= 900; }
        int mapStart() const { return tableBand().getX() + tableBand().getWidth() * 46 / 100; }
        int rowPitch() const
        {
            if (! wide()) return kPitch;
            const int available = tableBand().getHeight() - kHeadH;
            return juce::jlimit (17, 23, available / (available >= 136 ? 8 : 6));
        }
        int cellHeight() const { return wide() ? rowPitch() : kRowH; }

        int tableRowsH() const
        {
            const auto b = tableBand();
            const int h = juce::jmax (0, b.getHeight() - kHeadH);
            return wide() ? h / rowPitch() * rowPitch() : h;
        }

        int maxScroll() const
        {
            return juce::jmax (0, table_.count() * rowPitch() - tableRowsH());
        }

        //  The y a row's numbers start at. Everything that needs a row's
        //  position goes through here - paintTable, cellBounds, stripRect and
        //  rowAt - so the offset is added in exactly one place and the painter
        //  and the hit test cannot come to disagree about which row is where.
        int rowTop (int row) const
        {
            return tableBand().getY() + kHeadH + row * rowPitch() - scroll_;
        }

        //  Whether a row is whole on screen. A half-row is not a row - the same
        //  test paintTable has always made, lifted out so the hit test and the
        //  painter make it together instead of twice.
        bool rowShown (int row) const
        {
            if (row < 0 || row >= table_.count())
                return false;

            const auto band = tableBand();
            const int top = rowTop (row);
            return top >= band.getY() + kHeadH
                && top + rowPitch() <= band.getBottom();
        }

        //  Brings a row into view, the way ensureZoneVisible() brings a zone's
        //  keys into view - and for the same reason: a selection made with the
        //  arrow keys, or by a preset load, has to end up somewhere the eye can
        //  find it, or the table reads as broken rather than as scrolled.
        void ensureRowVisible (int index)
        {
            if (index < 0 || index >= table_.count())
                return;

            const int top = index * rowPitch();
            const int h = tableRowsH();

            if (top < scroll_)
                scroll_ = top;
            else if (top + rowPitch() > scroll_ + h)
                scroll_ = top + rowPitch() - h;

            scroll_ = juce::jlimit (0, maxScroll(), scroll_);
        }

        // The groove's horizontal span, which no row can change: every row is the
        // band wide, and the inset is paintStrip's own margin.
        juce::Range<int> stripTrackX() const
        {
            const auto band = tableBand();
            if (compact_)
                return { wide() ? mapStart() : band.getX(), band.getRight() };
            return { band.getX() + kStripInset, band.getRight() - kStripInset };
        }

        juce::Rectangle<int> stripRect (int row) const
        {
            if (row < 0 || row >= table_.count())
                return {};

            const auto band = tableBand();
            if (wide()) return { mapStart(), rowTop (row), band.getRight() - mapStart(), rowPitch() };
            return { band.getX(), rowTop (row) + cellHeight(), band.getWidth(), kStripH };
        }

        juce::Rectangle<int> stripTrack (int row) const
        {
            const auto strip = stripRect (row);
            const auto span = stripTrackX();
            return strip.isEmpty() ? strip : strip.reduced (0, kStripInset).withX (span.getStart()).withWidth (span.getLength());
        }

        //  Where a row's range ends are drawn: the low key's left edge and the
        //  high key's right, which is zoneBlock()'s pair and ZoneRangeBar's. One
        //  range, three drawings, one pair of edges. -1 when the keyboard has not
        //  been laid out yet - zonebar::keyX says so, because nothing is anywhere
        //  yet.
        float stripEdgeX (int row, bool isLow) const
        {
            if (row < 0 || row >= table_.count())
                return -1.0f;

            const auto& r = table_.rows[(size_t) row];
            return mapKeyX (isLow ? r.lowKey : r.highKey,
                            isLow ? zonebar::KeyEdge::left : zonebar::KeyEdge::right);
        }

        //  The x a strip can actually show: its track, cut down to the keys'
        //  window. Not a second opinion about where the keys are - it is the
        //  keyboard's own rectangle, which is the space mapKeyX() is expressed in.
        juce::Range<float> stripVisibleX() const
        {
            if (keyboard_.getWidth() <= 1)
                return {};

            const auto track = stripTrackX();
            const float kx = (float) keyboard_.getX();
            const float l = juce::jmax ((float) track.getStart(), kx);
            const float r = juce::jmin ((float) track.getEnd(), kx + (float) keyboard_.getWidth());
            return { l, juce::jmax (l, r) };
        }

        //  Whether an end of the range is on the strip, and so whether it has a
        //  handle. A range that runs past the window is clipped at the track's
        //  edge (paintStrip's reduceClipRegion), and that edge is the window's end
        //  rather than the range's - a handle drawn there would be a handle that
        //  moves the range by something other than what the pointer says.
        //
        //  The map answers this question the same way and does not have to say so
        //  out loud: zoneBlock() returns an unclipped block, and hitZoneAt() calls
        //  a press "an edge" only within kEdgePx of one, so a block clipped at the
        //  plot's edge reads there as its middle.
        bool stripGripShown (int row, bool isLow) const
        {
            const float x = stripEdgeX (row, isLow);
            if (x < 0.0f)
                return false;

            const auto vis = stripVisibleX();
            return juce::roundToInt (x) >= juce::roundToInt (vis.getStart())
                && juce::roundToInt (x) <= juce::roundToInt (vis.getEnd());
        }

        //  A handle as drawn: kStripGripW wide and centred on the end it moves,
        //  and taller than the groove so it reads as sitting on the bar rather
        //  than as part of it - which is what makes "this end" a thing to aim at.
        juce::Rectangle<int> gripBounds (int row, bool isLow) const
        {
            const auto track = stripTrack (row);
            return { juce::roundToInt (stripEdgeX (row, isLow)) - kStripGripW / 2,
                     track.getY() - 2, kStripGripW, track.getHeight() + 4 };
        }

        //  The part of a bar that is on the strip: the range, cut to the track the
        //  way it is cut when it is drawn. A range wider than the window still has
        //  a body to slide, which is what the handle on the keys does with the same
        //  clamp (ZoneRangeBar::stripArea).
        juce::Range<float> stripBarX (int row) const
        {
            const auto track = stripTrackX();
            const float a = juce::jmax ((float) track.getStart(), stripEdgeX (row, true));
            const float b = juce::jmin ((float) track.getEnd(),   stripEdgeX (row, false));
            return { a, juce::jmax (a, b) };
        }

        //  Which row a point is in, or -1. The step is kPitch - the numbers plus
        //  the strip - not kRowH: a press on the strip under a row still means
        //  that row, which is what makes its root mark read as "this row's"
        //  rather than as nobody's. The last row, when the band cannot fit it
        //  whole, is not a row you can press - the same test paintTable's loop
        //  makes, so a click cannot land on a row that was never drawn.
        int rowAt (juce::Point<int> p) const
        {
            const auto band = tableBand();
            const int y = p.y - band.getY() - kHeadH + scroll_;
            if (y < 0)
                return -1;

            const int row = y / rowPitch();
            return rowShown (row) ? row : -1;
        }

        //  What a press on a strip would begin, or nothing. The three parts are
        //  the keyboard handle's three parts, asked in its order
        //  (ZoneRangeBar::mouseDown): the ends first, because they are the parts
        //  that are drawn as handles, then the body between them.
        //
        //  A part that is not on screen is not asked about at all. That is not
        //  tidiness - it is the difference between a drag that follows the pointer
        //  and one that does not, because a clipped end is not where the range
        //  ends.
        //
        //  A press on the groove outside the bar is none of the three, and answers
        //  Grab::none: the strip is a window onto 128 keys, so most of a groove is
        //  empty, and "press the empty part" is not a gesture anybody meant.
        StripHit stripAt (juce::Point<int> p) const
        {
            StripHit out;

            const int row = rowAt (p);
            if (row < 0)
                return out;

            if (compact_ && stripGripShown (row, true) && gripBounds (row, true).contains (p))
                return { row, Grab::lowEdge };
            if (compact_ && stripGripShown (row, false) && gripBounds (row, false).contains (p))
                return { row, Grab::highEdge };
            if (! stripTrack (row).contains (p))
                return out;

            const float half = (float) kStripGripW * 0.5f;

            if (stripGripShown (row, true)
                && std::abs ((float) p.x - stripEdgeX (row, true)) <= half)
            {
                out.zone = row;
                out.part = Grab::lowEdge;
                return out;
            }

            if (stripGripShown (row, false)
                && std::abs ((float) p.x - stripEdgeX (row, false)) <= half)
            {
                out.zone = row;
                out.part = Grab::highEdge;
                return out;
            }

            const auto bar = stripBarX (row);
            if (bar.getLength() > 0.0f
                && (float) p.x >= bar.getStart() && (float) p.x <= bar.getEnd())
            {
                out.zone = row;
                out.part = Grab::stripWhole;
            }

            return out;
        }

        // Which column a point is in, by the same rectangles paintTable draws the
        // numbers into. -1 for the pad either side of the band, which is the
        // honest answer and is what makes a click there mean "just select".
        int columnAt (juce::Point<int> p) const
        {
            const auto cols = tableColumns (tableBand());
            for (int i = 0; i < (int) cols.size(); ++i)
                if (p.x >= cols[(size_t) i].getX() && p.x < cols[(size_t) i].getRight())
                    return i;
            return -1;
        }

        // A cell as painted: the column's x and width, the row's y and height.
        // Built from the two functions paintTable itself uses, so the box the
        // field lands in is the box the number was drawn in - the same reason
        // zoneBlock() exists for the map.
        juce::Rectangle<int> cellBounds (int row, int col) const
        {
            if (row < 0 || row >= table_.count() || col < 0 || col > kColAudio)
                return {};

            const auto band = tableBand();
            const auto cols = tableColumns (band);
            return { cols[(size_t) col].getX(),
                     rowTop (row),
                     cols[(size_t) col].getWidth(),
                     cellHeight() };
        }

        //  What the field is filled with when a cell opens, which is now the
        //  same string the cell was drawn with.
        //
        //  It used to be the raw number, and the number is not what the column
        //  says: the table draws ROOT as "D#-1" and the field held 15, so
        //  opening a cell to nudge it read as the overlay having changed the
        //  value. The old comment here argued that a field "has to contain what
        //  you type" - which is true, and is exactly why the field has to be
        //  able to read back what it wrote. noteFromText() below is that
        //  reader. One speller used in both directions cannot disagree with
        //  itself the way two spellers can.
        juce::String cellText (const sampleedit::ZoneRow& r, int col) const
        {
            switch (col)
            {
                case kColRoot: return noteLabel (r.root);
                case kColLow:  return noteLabel (r.lowKey);
                case kColHigh: return noteLabel (r.highKey);
                case kColGain: return juce::String (r.gain, 1);
                default:       return {};
            }
        }

        //  The inverse of noteLabel(): what a typed "D#-1" means as a MIDI key.
        //  This is the only place a note name is read, and it is deliberately
        //  the mirror of the one place a note name is written.
        //
        //  Three shapes, because three things arrive in this box. A bare number
        //  is the MIDI key - what this column held before it learned to spell,
        //  and what a value pasted out of a trace looks like. A name is a
        //  letter, an optional accidental, and an octave ("C3", "C#3", "Db3") -
        //  and the octave is what makes it a name rather than a guess: there are
        //  eleven C's on this keyboard, and picking one for the user is picking
        //  a value they did not ask for. Anything else returns false, which is
        //  not the same as key 0: getDoubleValue() on "D#-1" is 0, and 0 is
        //  C-2, so without this a typo would be written as a key nobody typed.
        bool noteFromText (const juce::String& raw, int& key) const
        {
            const auto t = raw.trim();
            if (t.isEmpty())
                return false;

            const auto first = t[0];

            //  A number. '+', '-' and '.' are allowed anywhere in it, so a
            //  pasted "-1" or "60.0" is still a key rather than a name that
            //  starts with a letter it does not have - and a stray letter
            //  anywhere in the run ("6x0") is neither.
            if (first == '-' || first == '+' || first == '.'
                || juce::CharacterFunctions::isDigit (first))
            {
                for (int i = 0; i < t.length(); ++i)
                {
                    const auto c = t[i];
                    if (! (juce::CharacterFunctions::isDigit (c)
                           || c == '-' || c == '+' || c == '.'))
                        return false;
                }

                key = juce::roundToInt (t.getDoubleValue());
                return true;
            }

            //  A name. Uppercased first, so "db3" and "Db3" are one thing - the
            //  column spells with sharps (noteLabel asks for them), and reading
            //  both spellings is the whole point of typing a name at all.
            const auto up = t.toUpperCase();
            const int semi = semitoneOf (up[0]);
            if (semi < 0)
                return false;

            int acc = 0, i = 1;
            while (i < up.length())
            {
                const auto c = up[i];
                if (c == '#')      { ++acc; ++i; }
                else if (c == 'B') { --acc; ++i; }   // "Bb3": B is the letter at 0, a flat at 1
                else               break;
            }

            const auto oct = up.substring (i).trim();
            if (oct.isEmpty())
                return false;

            for (int j = 0; j < oct.length(); ++j)
            {
                const auto c = oct[j];
                if (! (juce::CharacterFunctions::isDigit (c) || (j == 0 && c == '-')))
                    return false;
            }

            //  The keyboard's own spelling, read rather than copied: JUCE puts
            //  the octave at note / 12 + (octaveForMiddleC - 5), and this is
            //  that sentence solved for note. Reading it means a re-tuned
            //  keyboard moves the parser with the label instead of one of them
            //  drifting - the same reason noteLabel() reads it too.
            const int base = (oct.getIntValue() - (keyboard_.getOctaveForMiddleC() - 5)) * 12;

            key = base + semi + acc;
            return key >= 0 && key <= kMidiMax;
        }

        static int semitoneOf (juce::juce_wchar letter)
        {
            switch (letter)
            {
                case 'C': return 0;
                case 'D': return 2;
                case 'E': return 4;
                case 'F': return 5;
                case 'G': return 7;
                case 'A': return 9;
                case 'B': return 11;
                default:  return -1;
            }
        }

        // A cell's own value as a key, for the arrows: ROOT / L-KEY / H-KEY are
        // all keys and all step by one, they just live in three columns.
        static int cellKeyOf (const sampleedit::ZoneRow& r, int col)
        {
            switch (col)
            {
                case kColLow:  return r.lowKey;
                case kColHigh: return r.highKey;
                default:       return r.root;
            }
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
        //  Compact's band: the three controls that are not captions, right
        //  aligned, with no heading and no close disc. Same painter and same
        //  rectangles the hit test above reads - a disc drawn somewhere other
        //  than where the press is looked for is the failure this page has
        //  already shipped once.
        void paintActions (juce::Graphics& g)
        {
            const auto band = titleBand();

            g.setColour (kHeadingBg.withAlpha (0.85f));
            g.fillRect (band);

            auto info = band.withRight (autoMapRect().getX()).reduced (kPad + 3, 0);
            g.setColour (kHeadingText);
            g.setFont (valueFont (12.0f));
            const auto offsets = offsetArea();
            auto name = offsets.isEmpty() ? info : info.withRight (offsets.getX() - 6);
            if (titleHot_ != TitleHot::none)
            {
                g.drawText (titleHot_ == TitleHot::autoMap ? "Distribute all ranges and roots evenly"
                            : titleHot_ == TitleHot::plus ? "Add an empty zone"
                            : "Remove the selected zone", name, juce::Justification::centredLeft);
            }
            else if (juce::isPositiveAndBelow (table_.selected, table_.count()))
            {
                const auto& z = table_.rows[(size_t) table_.selected];
                auto range = offsets.isEmpty() ? name.removeFromRight (juce::jmin (160, name.getWidth() / 2))
                                               : info.withLeft (offsets.getRight());
                g.drawText (z.name.isEmpty() ? "Unnamed zone" : z.name, name, juce::Justification::centredLeft);
                g.setFont (labelFont (12.0f));
                g.drawText (noteLabel (z.lowKey) + " - " + noteLabel (z.highKey)
                            + "     Root " + noteLabel (z.root), range, juce::Justification::centredRight);
            }

            paintRoundButton (g, plusRect(), "+", table_.count() < vital::Sample::kMaxZones,
                              titleHot_ == TitleHot::plus);
            paintRoundButton (g, minusRect(), "-", table_.count() > 1,
                              titleHot_ == TitleHot::minus);
            paintRoundButton (g, autoMapRect(), "AUTO", ! zonesAreEven(),
                              titleHot_ == TitleHot::autoMap);

            g.setColour (kBorder.withAlpha (0.55f));
            g.fillRect (band.getX(), band.getBottom() - 1, band.getWidth(), 1);
        }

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
            g.setFont (osui::uifont::font (osui::metrics::kFontEmphasis, true));
            g.drawText ("ZONE MAP", band.withTrimmedLeft (kPad + 17),
                        juce::Justification::centredLeft, false);

            //  How many zones there are, and how to leave the overlay. Both are
            //  instructions; at 0.5 of kBodyText (2.2:1) they were the faintest
            //  words in a header that is otherwise all headings.
            g.setColour (kOffText);
            g.setFont (labelFont (10.0f));
            g.drawText (juce::String (table_.count()) + (table_.count() == 1 ? " zone" : " zones")
                            + "   ESC / x closes",
                        band.withTrimmedRight (kTitleH * 3 + kAutoMapW),
                        juce::Justification::centred, false);

            paintRoundButton (g, closeRect(), "x", true, titleHot_ == TitleHot::close);
            paintRoundButton (g, plusRect(), "+", table_.count() < vital::Sample::kMaxZones,
                              titleHot_ == TitleHot::plus);
            paintRoundButton (g, minusRect(), "-", table_.count() > 1,
                              titleHot_ == TitleHot::minus);

            //  AUTO is the one button in this band that carries a word, because
            //  "lay every zone's range and root out evenly over the keyboard" has
            //  no glyph. - / + are a size and x is a close; everybody already
            //  knows those.
            //
            //  Disabled exactly when it would change nothing, which is the state
            //  it is in on a freshly seeded table. A button that looks pressable
            //  and then does nothing is the failure this project keeps re-learning.
            paintRoundButton (g, autoMapRect(), "AUTO", ! zonesAreEven(),
                              titleHot_ == TitleHot::autoMap);
        }

        void paintRoundButton (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& glyph,
                               bool enabled, bool hot)
        {
            const auto rf = r.toFloat();
            const bool lit = enabled && hot;

            //  A hovered button takes a wash of the module's accent and a full
            //  accent rim (0.55 -> 1.0), so the pointer's target is visible
            //  before the press - the same answer the table's spin arrows give.
            const juce::Colour face = lit
                ? juce::Colour (kWidgetBg).interpolatedWith (juce::Colour (kAccentOsc.base), 0.16f)
                : juce::Colour (kWidgetBg);

            //  A disc, because that is what a button is everywhere else in this
            //  UI - the panel switchers, the dock lamps, the sample page's own
            //  round controls. The flat branch keeps the old rounded square, so a
            //  skin that does not ask for neu draws exactly what it drew before.
            //
            //  A stadium instead when the rectangle is wider than it is tall,
            //  which is what a *word* needs: "AUTO" in a 20px disc would be four
            //  letters in a two-pixel font. One step out from a disc is a capsule,
            //  so the band's buttons stay one family rather than two shapes with
            //  no rule between them.
            const bool wide = rf.getWidth() > rf.getHeight() * 1.25f;
            const float capsule = rf.getHeight() * 0.5f;

            if (neu::on() && ! wide)
            {
                neu::raisedDisc (g, rf, face);
            }
            else if (wide)
            {
                g.setColour (face);
                g.fillRoundedRectangle (rf, capsule);
                g.setColour (kBorder.withAlpha (0.6f));
                g.drawRoundedRectangle (rf.reduced (0.5f), capsule, 1.0f);
            }
            else
            {
                g.setColour (face);
                g.fillEllipse (rf);
                g.setColour (kBorder.withAlpha (0.6f));
                g.drawEllipse (rf, 1.0f);
            }

            g.setColour (kAccentOsc.base.withAlpha (enabled ? (lit ? 1.0f : 0.55f) : 0.18f));
            if (wide)
                g.drawRoundedRectangle (rf.reduced (0.5f), capsule, 1.0f);
            else
                g.drawEllipse (rf.reduced (0.5f), 1.0f);

            g.setColour (enabled ? kHeadingText : kOffText);
            g.setFont (labelFont (wide ? 10.0f : 13.0f));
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
            g.setFont (osui::uifont::font (osui::metrics::kFontTitle, true));
            g.drawText (title, strip.withTrimmedLeft (kPad + 14),
                        juce::Justification::centredLeft, false);

            if (hint.isNotEmpty())
            {
                //  The same floor as the band's count: this is a sentence the
                //  overlay says to the user, not a shadow of the title.
                g.setColour (kOffText);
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
            if (compact_)
            {
                g.setColour (kWidgetBg);
                g.fillRect (band);
            }
            else
                paintPlate (g, band.withTrimmedBottom (kPad / 2));

            const auto cols = tableColumns (band);

            // Header. The four number columns are centred in the same sub-
            // rectangle the numbers are centred in - i.e. with the arrows' width
            // taken off the right - so the heading sits over its own column of
            // values rather than over the stepper beside them.
            auto head = band.removeFromTop (kHeadH);
            g.setColour (kHeadingBg.withAlpha (0.45f));
            g.fillRect (head);
            //  Column headings over a table of numbers. A heading names its
            //  column or the column is a guess; 0.55 of kBodyText (2.5:1) named
            //  nothing.
            g.setColour (kOffText);
            g.setFont (valueFont (11.0f));
            drawCell (g, head, cols[0], "NAME");
            drawCell (g, head, cols[1], "ROOT",  juce::Justification::centred, kSpinW);
            drawCell (g, head, cols[2], "LOW", juce::Justification::centred, kSpinW);
            drawCell (g, head, cols[3], "HIGH", juce::Justification::centred, kSpinW);
            drawCell (g, head, cols[4], "GAIN",  juce::Justification::centred, kSpinW);
            drawCell (g, head, cols[5], "LENGTH");
            if (wide()) g.drawText ("KEY RANGE", head.withLeft (mapStart()), juce::Justification::centred);

            g.setColour (kBorder.withAlpha (0.45f));
            g.fillRect (band.getX(), head.getBottom(), band.getWidth(), 1);

            //  The longest audio in the table, in seconds: the denominator every
            //  row's bar in the AUDIO column is measured against. One number for
            //  the whole table, so two rows can be compared by eye against each
            //  other rather than only against an absolute. Computed per paint
            //  rather than cached - the bank version is already what says the
            //  table moved, and a second cache would be a second thing to keep
            //  in step with it.
            double longest = 0.0;
            for (int i = 0; i < table_.count(); ++i)
                longest = juce::jmax (longest, audioSecs (table_.rows[(size_t) i]));

            //  A row is two halves now: the numbers, and the range strip under
            //  them that draws the same low/high pair the map above and the
            //  handle below draw - a third view of one range, on the keys' own
            //  axis, so "this row is these keys" survives the trip from the table
            //  to the keyboard. The step from row to row is therefore kPitch, not
            //  kRowH, and that is the one number rowAt() and cellBounds() have to
            //  agree with or a click lands on the row above the one it aimed at.
            for (int i = 0; i < table_.count(); ++i)
            {
                //  A half-row is not a row, and neither is one scrolled off the
                //  top - the same test rowAt() makes, so a press cannot land on
                //  a row that was never drawn. This used to read `break`, which
                //  was the same statement while the table could not scroll, and
                //  became the bug the day it could.
                if (! rowShown (i))
                    continue;

                const int top = rowTop (i);

                auto line = juce::Rectangle<int> (band.getX(), top, band.getWidth(), rowPitch());

                const bool sel = (i == table_.selected);
                const auto& r = table_.rows[(size_t) i];

                // The wash covers the whole pitch, because the two halves are one
                // row: a highlight that stopped at the numbers would read as the
                // strip below belonging to whoever comes next.
                if (sel)
                {
                    // A wash and a rail, not a bar of colour. An accent at 0.22
                    // across a whole row was the loudest thing on the sheet, and
                    // the row still has to read as one of sixteen.
                    const auto hl = line.toFloat().reduced (2.0f, 1.0f);
                    g.setColour (kAccentOsc.base.withAlpha (0.11f));
                    g.fillRoundedRectangle (hl, 4.0f);
                    g.setColour (kAccentOsc.base);
                    g.fillRoundedRectangle (hl.withWidth (3.0f).withHeight ((float) cellHeight() - 2), 1.5f);
                }
                else if (i % 2 == 1)
                {
                    g.setColour (kWidgetBg.withAlpha (0.25f));
                    g.fillRect (line);
                }

                // Split after the wash: `row` is the numbers. The strip under them
                // is not kept here any more - it is asked for by row index now,
                // through the same stripRect() the hit test asks, so that the strip
                // a press can take hold of and the strip that was drawn are one
                // rectangle rather than two that agree today.
                auto row = line.removeFromTop (cellHeight());

                const auto textCol = sel ? kHeadingText : kBodyText.withAlpha (0.9f);

                // The row's own colour swatch, so the table and the map are
                // obviously the same seven zones and not two lists.
                if (! compact_ && ! sel)
                {
                    g.setColour (zoneColour (i));
                    g.fillRoundedRectangle (row.withWidth (7).reduced (2, 5).toFloat(), 1.5f);
                }

                g.setColour (textCol);
                g.setFont (sel ? valueFont (12.0f) : labelFont (12.0f));

                g.drawText (r.name.isEmpty() ? "Unnamed zone" : r.name, cellRect (row, cols[0]).reduced (3, 0),
                            juce::Justification::centredLeft, true);

                //  Centred in what is left of the cell after the arrows, so the
                //  column reads as a value with a stepper rather than as a value
                //  shoved to one side by one.
                drawCell (g, row, cols[1], noteLabel (r.root),    juce::Justification::centred, kSpinW);
                drawCell (g, row, cols[2], noteLabel (r.lowKey),  juce::Justification::centred, kSpinW);
                drawCell (g, row, cols[3], noteLabel (r.highKey), juce::Justification::centred, kSpinW);
                drawCell (g, row, cols[4], juce::String (r.gain, 1) + " dB",
                          juce::Justification::centred, kSpinW);

                //  The column's number half: the row's length, in seconds - the
                //  same quantity the bar beside it draws. It used to read
                //  "44100 @ 44.1k" (samples and rate), which is what the caption
                //  under the name bar already spells out for the selected zone,
                //  and which is two readings where this column has room for one.
                //  The length is the one of the three that no other part of the
                //  page shows, and it is the unit the bar is drawn in, so the
                //  number and the bar say the same thing rather than two.
                //  "no audio" is the cell's whole reading when a zone has no
                //  sample - the row's other columns say nothing either, so this
                //  word is the only thing that explains the empty row. 0.35 of
                //  kBodyText was 1.9:1.
                g.setColour (r.hasSample ? textCol : kOffText);
                drawCell (g, row, cols[5].withWidth (juce::jmin (60, cols[5].getWidth())), (r.hasSample && r.pcmRate > 0)
                                            ? juce::String (audioSecs (r), 2) + " s"
                                            : juce::String ("no audio"));

                //  The same fact as a length, at the right end of the same
                //  column. See paintAudioBar.
                paintAudioBar (g, cellRect (row, cols[5]), r, longest, sel);

                //  The steppers, then the strip. Both are the row's, and both go
                //  after the text so neither is painted over by it.
                for (int c = kColRoot; c <= kColGain; ++c)
                    paintSpin (g, cellRect (row, cols[(size_t) c]), sel,
                               (hoverRow_ == i && hoverCol_ == c) ? hoverDir_ : 0);

                paintStrip (g, i, r, sel);
            }

            paintScrollHint (g);
        }

        //  That there are more rows than fit, and where in the list you are.
        //
        //  The wheel already scrolled the table, and a wheel is invisible state:
        //  before this the only hint that row 17 existed was that the last
        //  visible row was cut off mid-strip, which reads as a drawing fault
        //  rather than as a list. Past ~16 zones that is the normal case rather
        //  than the edge one - denseZones() - so the table needs to say it.
        //
        //  Drawn rather than a juce::ScrollBar child: the band already clips its
        //  rows by hand (rowShown), and a real ScrollBar would be a second
        //  opinion about the same geometry - the failure this file's comment at
        //  the top calls out.
        void paintScrollHint (juce::Graphics& g)
        {
            const int maxs = maxScroll();
            if (maxs <= 0)
                return;

            const auto band = tableBand();
            const auto track = juce::Rectangle<int> (band.getRight() - 5, band.getY() + kHeadH + 2,
                                                     3, juce::jmax (0, band.getHeight() - kHeadH - 4))
                                   .toFloat();
            if (track.getHeight() < 12.0f)
                return;

            const float visible = (float) tableRowsH();
            const float total = visible + (float) maxs;
            const float h = juce::jmax (16.0f, track.getHeight() * (visible / juce::jmax (1.0f, total)));
            const float y = track.getY() + (track.getHeight() - h) * ((float) scroll_ / (float) maxs);

            g.setColour (kBodyText.withAlpha (0.10f));
            g.fillRoundedRectangle (track, 1.5f);
            g.setColour (kAccentOsc.base.withAlpha (0.55f));
            g.fillRoundedRectangle (track.withY (y).withHeight (h), 1.5f);
        }

        //  Where a cell's two arrows are, or nothing when the cell is too narrow
        //  to hold a number and them as well - the number wins, because a cell
        //  that cannot show its value is not a cell.
        static juce::Rectangle<int> spinRect (juce::Rectangle<int> cell)
        {
            if (cell.getWidth() < kSpinW + 30)
                return {};

            return cell.removeFromRight (kSpinW).reduced (2, 1);
        }

        //  The arrows themselves. Drawn always rather than on hover, because the
        //  point of them is that a one-step edit is visible without knowing that
        //  a cell opens into a field; the hover state only says *which half* the
        //  mouse is on, so a press is predictable before it happens.
        void paintSpin (juce::Graphics& g, juce::Rectangle<int> cell, bool sel, int hoverDir)
        {
            auto sp = spinRect (cell);      // not const: removeFromTop mutates it
            if (sp.isEmpty())
                return;

            const auto up = sp.removeFromTop (sp.getHeight() / 2);
            const auto down = sp;

            const juce::Colour idle = sel ? kHeadingText.withAlpha (0.45f)
                                          : kBodyText.withAlpha (0.30f);
            const juce::Colour lit  = sel ? kHeadingText : kBodyText.withAlpha (0.95f);

            paintArrow (g, up,   true,  hoverDir > 0 ? lit : idle);
            paintArrow (g, down, false, hoverDir < 0 ? lit : idle);
        }

        static void paintArrow (juce::Graphics& g, juce::Rectangle<int> r, bool up,
                                juce::Colour c)
        {
            const float cx = (float) r.getCentreX();
            const float cy = (float) r.getCentreY();
            const float w = 3.4f, h = 2.6f;

            juce::Path t;
            if (up)
                t.addTriangle (cx, cy - h, cx - w, cy + h * 0.72f, cx + w, cy + h * 0.72f);
            else
                t.addTriangle (cx, cy + h, cx - w, cy - h * 0.72f, cx + w, cy - h * 0.72f);

            g.setColour (c);
            g.fillPath (t);
        }

        //  Which way a press at p would step a cell: +1 on the upper arrow, -1 on
        //  the lower, 0 anywhere else - including the cell's number, which is
        //  what opens the field. Reading it is the whole of "the arrows are
        //  buttons and the number is not".
        int spinDirAt (juce::Point<int> p, int row, int col) const
        {
            if (row < 0 || row >= table_.count() || ! isEditableColumn (col))
                return 0;

            const auto sp = spinRect (cellBounds (row, col));
            if (sp.isEmpty() || ! sp.contains (p))
                return 0;

            return p.y < sp.getCentreY() ? 1 : -1;
        }

        //  The strip under a row: that row's key range, drawn where the keys are.
        //
        //  It is a control now, not a picture. It used to be read-only, on the
        //  argument that a third place to drag a range is a third place to get it
        //  wrong. That was true and is not the whole account: the strip is 14px of
        //  every row (kStripH - which is why the table shows 12 rows and not 24),
        //  so a strip that only draws is a price already paid for a picture.
        //  Making it draggable spends that price on the gesture it already looks
        //  like it has.
        //
        //  All three of its parts write through commitRow, exactly as the map's
        //  edges and the keyboard's handle do, so a range dragged here and a range
        //  dragged there cannot come to mean two things. The two ends are drawn,
        //  and grabbable, only where they are on screen (stripGripShown).
        void paintStrip (juce::Graphics& g, int row, const sampleedit::ZoneRow& r, bool sel)
        {
            const auto strip = stripRect (row);
            if (strip.getHeight() < 6)
                return;

            const auto track = stripTrack (row);
            if (track.getWidth() < 8)
                return;

            const auto tf = track.toFloat();

            //  The groove is the whole window the strip can show, so a range that
            //  covers less than all of it reads as a position and not only as a
            //  bar of colour.
            g.setColour (kBodyText.withAlpha (0.09f));
            g.fillRoundedRectangle (tf.reduced (0.0f, 2.0f), 2.0f);

            //  The range, on the keys' own axis: mapKeyX is the function the map
            //  above draws its blocks with and the handle below is positioned by,
            //  so a strip here and a block there are two drawings of one range
            //  rather than two ranges that happen to look alike. Asked through
            //  stripEdgeX(), which is also what stripAt() hit tests against - so the
            //  bar a press can take hold of is this bar, not a second opinion about
            //  where it is.
            const float x0 = stripEdgeX (row, true);
            const float x1 = stripEdgeX (row, false);

            const bool bodyHot = (hoverStripRow_ == row && hoverStrip_ == Grab::stripWhole);
            const juce::Colour col = zoneColour (row);

            {
                //  Clipped to the track, because a range is not: a zone running
                //  past the window's edge ends at the edge here exactly as it does
                //  up there.
                juce::Graphics::ScopedSaveState clipped (g);
                g.reduceClipRegion (track);

                const auto bar = juce::Rectangle<float> (x0, tf.getY(),
                                                         juce::jmax (2.0f, x1 - x0),
                                                         tf.getHeight());
                g.setColour (col.withAlpha (bodyHot ? 0.80f : (sel ? 0.55f : 0.32f)));
                g.fillRoundedRectangle (bar, 2.5f);
                g.setColour (col.withAlpha (bodyHot || sel ? 1.0f : 0.6f));
                g.drawRoundedRectangle (bar.reduced (0.5f), 2.5f, 1.0f);

                //  The root, as the notch the map uses for the same fact - so the
                //  two views say "this key" the same way.
                const float rx = mapKeyX (r.root, zonebar::KeyEdge::centre);
                g.setColour (sel ? kHeadingText : col);
                g.fillRect (juce::Rectangle<float> (rx - 0.75f, tf.getY() + 1.0f, 1.5f,
                                                    tf.getHeight() - 2.0f));
            }

            //  The two ends, drawn last and outside the clip, because a handle has
            //  to sit proud of the groove to read as a handle - the same reason the
            //  handle on the keys is a triangle 22px tall over a 4px strip.
            for (int side = 0; side < 2; ++side)
            {
                const bool isLow = (side == 0);
                if (! stripGripShown (row, isLow))
                    continue;

                const bool hot = (hoverStripRow_ == row
                                  && hoverStrip_ == (isLow ? Grab::lowEdge : Grab::highEdge));
                const auto base = sel ? kHeadingText : kBodyText;

                g.setColour (base.withAlpha (hot ? 1.0f : (sel ? 0.85f : 0.45f)));
                g.fillRoundedRectangle (gripBounds (row, isLow).toFloat(), 2.0f);
            }
        }

        //  A row's audio as a length in seconds, or 0 when there is nothing to
        //  measure. One definition, because the number in the AUDIO column and
        //  the bar beside it are the same quantity seen twice, and two
        //  divisions of pcmLength by pcmRate are two chances for the number and
        //  the shape to disagree.
        static double audioSecs (const sampleedit::ZoneRow& r)
        {
            return (r.hasSample && r.pcmRate > 0)
                     ? (double) r.pcmLength / (double) r.pcmRate
                     : 0.0;
        }

        //  The AUDIO column's second reading: the row's audio as a length. This
        //  is the one question a multisample asks that a pair of numbers cannot
        //  answer at a glance - "which of these zones is the long one" - and it
        //  is asked constantly, because a zone with no audio is a silent key and
        //  a zone with 40ms of audio is a click.
        //
        //  Drawn from ZoneRow's own pcmLength/pcmRate, which the engine already
        //  hands over with the zone (SampleEdit.h:109) - so this is a drawing
        //  and not a read, and nothing in the engine moves.
        //
        //  `longest` is the table's longest row, so a bar reads as a fraction of
        //  the set and not of an absolute: 3s against 1.5s is 2:1 whatever the
        //  sample rate is. A row with no audio gets the empty track and nothing
        //  in it - the same statement the grey "no audio" makes, in the one form
        //  that can be compared across rows.
        static void paintAudioBar (juce::Graphics& g, juce::Rectangle<int> cell,
                                   const sampleedit::ZoneRow& r, double longest, bool sel)
        {
            auto area = cell.withTrimmedRight (3);

            //  The band the number owns reserves space for longer times, plus
            //  the gap that keeps the bar from reading as part of the number.
            //  The bar takes what is left, up to a cap - past ~96px a longer bar
            //  says nothing a 96px one did not, and the extra is better spent on
            //  NAME. Below 24px the bar would be a stub, so it is not drawn and
            //  the column reads as the number alone, which is what it was before
            //  there were bars.
            const int barW = juce::jlimit (0, 96, area.getWidth() - 60);
            if (barW < 24)
                return;

            auto track = area.removeFromRight (barW).toFloat();
            track = track.withSizeKeepingCentre ((float) barW, 5.0f);

            g.setColour (kBodyText.withAlpha (0.11f));
            g.fillRoundedRectangle (track, 2.5f);

            if (longest <= 0.0)
                return;

            const float frac = (float) juce::jlimit (0.0, 1.0, audioSecs (r) / longest);
            if (frac <= 0.0f)
                return;

            g.setColour (sel ? kAccentOsc.base : kAccentOsc.base.withAlpha (0.62f));
            g.fillRoundedRectangle (track.withWidth (juce::jmax (3.0f, track.getWidth() * frac)),
                                    2.5f);
        }

        void paintMap (juce::Graphics& g)
        {
            const auto band = mapBand();
            const auto plot = mapPlot();

            // The map and the keyboard below it are one panel, not two: they are
            // the same keys drawn twice, on one axis, so the block above a range
            // sits over the keys that range names. The plate spans both bands;
            // the keyboard band simply draws no second header.
            paintPanel (g, bodyBand().withTop (band.getY()).withTrimmedTop (kPad / 2),
                        "KEY MAP",
                        // The separator has to be decoded: juce::String's
                        // `const char*` constructor reads one byte to one
                        // codepoint, so a raw U+00B7 arrives on screen as two
                        // characters. tools/scan_utf8_literals.py.
                        juce::String::fromUTF8 (table_.count() == 1
                            ? "Click a key to play and set root  \xC2\xB7  Drag an edge to change the range"
                            : "Play keys to audition  \xC2\xB7  Edit ROOT in the table  \xC2\xB7  Drag an edge to change the range"));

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
            // Only the octaves the keyboard is showing: the map is a window now,
            // so a line for an octave outside it has no x inside the plot and
            // would be painted across the table above or the keys below.
            for (int key = 0; key <= kMidiMax; key += 12)
            {
                const float x = mapKeyX (key, zonebar::KeyEdge::left);

                if (x < (float) plot.getX() || x > (float) plot.getRight())
                    continue;

                g.setColour (kBodyText.withAlpha (key == 60 ? 0.30f : 0.13f));
                g.fillRect (x, (float) plot.getY(), 1.0f, (float) plot.getHeight());
            }

            // The blocks are clipped to the plot, because a zone's range is not:
            // a zone running past the window's edge is a block that would
            // otherwise be painted over the table above it and the keys below.
            // Clipped, the map reads as the window it is - the part of the range
            // you can see, ending at the edge, until the keyboard is scrolled to
            // bring the rest in.
            juce::Graphics::ScopedSaveState clipped (g);
            g.reduceClipRegion (plot);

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
                const float rx = mapKeyX (table_.rows[(size_t) i].root,
                                          zonebar::KeyEdge::centre);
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
        //
        // The four number columns are 100 wide rather than 46, which is the
        // width a cell had back when it was only a number. It is not a number
        // any more: it is a number and a pair of spin arrows, and 46 would leave
        // the number 30px once kSpinW has taken its 16.
        //
        //  Every width here is a floor and a ceiling rather than a fraction,
        //  because two bands have to work: the 1060px sheet this table was
        //  drawn on, and the ~610px picture it is docked into. A fraction
        //  serves one of them. A quarter of the compact band is 153 for a
        //  column whose content is a six-character length and a bar, and it
        //  came straight out of NAME: at the sheet width NAME had 386px, in
        //  the picture it had 59, and the zone names read "White N".
        //
        //  So the numbers take their ceiling on a wide band and give way to
        //  their floor on a narrow one, AUDIO does the same, and NAME - the
        //  only free-text column, and so the only one that gets better with
        //  width - keeps whatever is left. At the compact width that is
        //  610 - 4*87 - 130 = 132px, enough for "White Noise" and its swatch;
        //  at the sheet width it is 1048 - 4*100 - 170 = 478.
        std::array<juce::Rectangle<int>, 6> tableColumns (juce::Rectangle<int> band) const
        {
            if (wide()) band.setRight (mapStart());
            auto r = band.reduced (kPad, 0);
            std::array<juce::Rectangle<int>, 6> c {};

            const int numW   = juce::jlimit (58, 100, r.getWidth() / 8);
            const int audioW = juce::jlimit (62, 170, r.getWidth() / 5);

            c[5] = r.removeFromRight (audioW);                               // AUDIO
            c[4] = r.removeFromRight (juce::jmax (77, numW));                                 // GAIN
            c[3] = r.removeFromRight (numW);                                 // H-KEY
            c[2] = r.removeFromRight (numW);                                 // L-KEY
            c[1] = r.removeFromRight (numW);                                 // ROOT
            c[0] = r;                                                        // NAME, the remainder

            return c;
        }

        // A cell as painted: the column's x and width, the row's y and height.
        // One construction, used by drawCell and by everything that has to aim
        // at a cell without drawing it (the spin arrows' hit test).
        static juce::Rectangle<int> cellRect (juce::Rectangle<int> row,
                                              juce::Rectangle<int> col)
        {
            return { col.getX(), row.getY(), col.getWidth(), row.getHeight() };
        }

        static void drawCell (juce::Graphics& g, juce::Rectangle<int>& row,
                              juce::Rectangle<int> col, const juce::String& text,
                              juce::Justification just = juce::Justification::centredLeft,
                              int rightTrim = 0)
        {
            // Columns were measured against the band, and `row` shares the band's
            // x, so a column is a rectangle with the row's y and the column's x
            // and width.
            g.drawText (text, cellRect (row, col).withTrimmedRight (rightTrim).reduced (3, 0),
                        just, false);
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
        OffsetField fine_ { *this, true }, pan_ { *this, false };
        sampleedit::ZoneTable table_;
        int bankVersion_ = -1;

        //  Compact: the same table in a page-sized rectangle instead of a sheet
        //  over the window. See setCompact() for what it gives up, and why each
        //  of the three bands it drops is the one that repeats something else.
        bool compact_ = false;

        //  How far the rows have been scrolled, in pixels. Rows are kPitch tall
        //  and the band fits however many it fits, so past that the table used
        //  to stop: paintTable's loop broke, rowAt answered -1, and every row
        //  below was both invisible and unpressable - while the + button goes
        //  on up to kMaxZones. This is the one number that moves, and rowTop()
        //  is the one place it is added, so the painter, the hit test and the
        //  published geometry cannot come to disagree about which row is where.
        int scroll_ = 0;

        // The bottom band. Declared after proc_ so it can be built from proc_'s
        // engine in the initialiser list. Two components share this rectangle:
        // the keys, and the range handle above them that takes the mouse only
        // where it draws something (ZoneRangeBar::hitTest). Declared after
        // keyboard_ because it is built from it.
        struct ZoneKeyboard final : osui::NeuKeyboard, juce::TooltipClient
        {
            explicit ZoneKeyboard (SampleZoneOverlay& overlay)
                : NeuKeyboard (*overlay.proc_.engine().getKeyboardState(), horizontalKeyboard),
                  owner (overlay) {}

            const SampleZoneOverlay& owner;
            bool externalLabels = false;
            juce::String getTooltip() override
            {
                const int key = getNoteAtPosition (getMouseXYRelative().toFloat());
                if (key < 0) return {};
                return owner.noteLabel (key) + " (MIDI " + juce::String (key) + ")  "
                     + (owner.table_.count() == 1 ? "Play and set the root."
                                                  : "Play without editing. Change ROOT in the table.");
            }

            juce::String getWhiteNoteText (int note) override
            {
                return externalLabels ? juce::String() : NeuKeyboard::getWhiteNoteText (note);
            }
        } keyboard_;
        osui::ZoneRangeBar bar_;

        Grab grab_ = Grab::none;
        int grabZone_ = -1;
        bool dragging_ = false;
        CursorKind cursor_ = CursorKind::normal;

        //  A strip slide's origin: the key the pointer went down on, and the pair
        //  the row held then. The origin is kept and not re-read, which is the
        //  whole difference between a move and a resize - and the same three values
        //  ZoneRangeBar keeps for its Edge::whole drag.
        int stripStartNote_ = 0;
        int stripStartLow_ = 0;
        int stripStartHigh_ = 0;

        // Which spin arrow the mouse is over, for the lit state. -1 / -1 / 0 is
        // "none", and the three are one fact: a row and a column with no
        // direction names no arrow, and a direction with no cell is nothing to
        // draw it on.
        int hoverRow_ = -1;
        int hoverCol_ = -1;
        int hoverDir_ = 0;

        //  And which part of which strip, for the same reason: an end is a handle
        //  and lights up under the pointer, and a body that slides has no other way
        //  to say that it slides.
        int  hoverStripRow_ = -1;
        Grab hoverStrip_ = Grab::none;
        TitleHot titleHot_ = TitleHot::none;

        // The cell field: one instance, moved onto whichever cell is open and
        // hidden the rest of the time. One rather than one per cell because the
        // table can be 128 rows and every row is thrown away and rebuilt by the
        // engine on every write; 128 fields would be 128 copies of a table that
        // is replaced wholesale to keep in step.
        //
        // editRow_/editCol_ are the cell the field is on, and editBank_ is the
        // table it was opened against. The three are one fact: a row index means
        // nothing without the table it indexes, and removeZone() shifts every row
        // below the one it drops, so a field left open across a removal would
        // otherwise write into a different zone than the one it is drawn over.
        // That is what the setters' own bounds guard is the second line of.
        juce::TextEditor edit_;
        int editRow_ = -1;
        int editCol_ = -1;
        int editBank_ = -1;

        // Frame state about the window rather than about the table, which is
        // why it is not editBank_: whether publish() has ever had a screen
        // origin to report, and what it was the last time it did. See the
        // branch in timerCallback.
        bool haveFrame_ = false;
        juce::Point<int> lastFrame_;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SampleZoneOverlay)
    };
}
