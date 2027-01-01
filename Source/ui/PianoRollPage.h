#pragma once
#include "ExportDialog.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

// Named rather than reached for, for the same reason RecordingPage.h names it:
// this page reads and writes the pattern the processor owns, so it needs the
// processor's definition and not whichever view below happened to pull it in.
#include "../PluginProcessor.h"
#include "../NotePattern.h"
#include "PresetDemoRoll.h"
#include "ProjectDemoSave.h"
#include "DemoProjectCopy.h"
#include "ErraSynthTheme.h"
#include "ModDrag.h"                // osui::moddrag::trace - the drag trail the REC page also writes
#include "NeuStyle.h"               // neu::inset - the toolbar channel
#include "PianoRollParts.h"         // the scale and chord tables, the ruler, the note inspector
#include "UiSettings.h"             // the page's own display switches (the settings sheet reads them)

// ============================================================================
//  The piano roll / step sequencer page: the eighth top-level tab.
//
//  A grid of cells - steps across, pitches down - that writes into the
//  NotePattern the processor owns. The page never touches the audio thread: it
//  edits proc_.notePattern() and calls proc_.notePatternChanged(), which takes
//  the snapshot the scheduler reads (see NoteSequencer.h). Forgetting that call
//  is the one bug that looks like "the grid does nothing", so every edit path
//  funnels through one helper, `pushEdit()`.
//
//  The grid draws a *step* grid - sixteen to the pattern by default, four to the
//  beat - because that is what the eye counts in and what the toolbar's 8/16/32
//  mean. The data underneath is in *ticks* (96 to the quarter note, so 24 to a
//  step): a note can sit between the lines, a nudge can move it a hair, and a
//  triplet is a real position rather than a rounding. The snap setting decides
//  which of those the mouse can reach; the model does not care either way. See
//  the header of NotePattern.h for why the number is 96.
//
//  The gestures, since there are more of them than a hint line can carry:
//
//    left, empty          place one note (Shift drags its length out). It is
//                         not a brush: dragging on empty space does nothing, so
//                         a press that lands beside a note cannot scribble a run
//    left, on a note      select it and drag to move it (the whole selection
//                         moves together); the right fifth resizes
//    right, on a note     delete it; keep the button down and drag to erase -
//                         every note the pointer crosses goes with it
//    Ctrl+drag            marquee select (Ctrl adds to what is selected)
//    middle / Shift+right pan the view
//    double-click, note   open the inspector - the four numbers, editable
//    double-click, empty  place a note there
//    Alt+wheel on a note  velocity     Ctrl+wheel   zoom the step width
//    Ctrl+Shift+wheel     row height   Shift+wheel  scroll sideways (as ever)
//
//  and the keyboard, which the grid only hears while it holds focus - which it
//  takes on any click, because a plugin's window does not otherwise hand keys
//  to a child. Del deletes, Ctrl+A selects all, Ctrl+C/X/V copy/cut/paste at
//  the pointer, Ctrl+D duplicates, Esc deselects, and the arrows nudge the
//  selection by one snap step / one semitone (Shift: an octave up or down).
//
//  The grid lives in a Viewport and sizes itself from its own content, not from
//  the page's height (§3.2 of the plan): a page that outgrows what the editor
//  gives it scrolls, and the dock is hidden on this tab rather than a layout
//  constant being moved to make room - moving one of those opens a hole on some
//  other page.
//
//  "Sync to the DAW" here means exactly one thing: EXPORT writes a .mid the user
//  drags in (or saves). No plugin can write notes into a host's own arrangement
//  - that is a format boundary, ADR-1, not a missing feature.
// ============================================================================
namespace osui
{
    class PianoRollPage : public juce::Component,
                          public ostheme::SkinAware
    {
    public:
        explicit PianoRollPage (ErraSynthAudioProcessor& p, std::shared_ptr<DemoTransport> transport = {});

        ~PianoRollPage() override
        {
            // The processor keeps the last preview frame if the editor closes
            // before mouseUp. Never commit over a replacement from elsewhere.
            if (pendingDrag_ && lastRev_ == proc_.notePatternRevision()
                && historyRev_ == proc_.patternHistoryRevision())
                proc_.notePatternChanged();
        }

        // The editor's 30 Hz timer. Re-reads the pattern when its revision moved
        // (the port, a project load, or another page wrote it) and advances the
        // playhead while the transport rolls.
        void syncFromEngine();
        bool keyPressed (const juce::KeyPress& key) override
        {
            // A prompt is an overlay, not a JUCE modal. Keep edit keys from
            // bubbling to the editor's patch history while either is open.
            if (copyPrompt_.isVisible()) return copyPrompt_.keyPressed (key) || demo_.keyPressed (key);
            if (savePrompt_.isVisible()) return savePrompt_.keyPressed (key) || demo_.keyPressed (key);
            return demo_.isVisible() && demo_.keyPressed (key);
        }

        // Open or close the settings sheet - the toolbar's SET button opens it,
        // the dismiss layer and any row that closes it take it away again.
        void showSettings (bool on);
        bool settingsOpen() const { return sheet_.isVisible(); }

        void refreshSkinColours() override;
        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        // ---- geometry, shared by the grid's paint and its hit test ----------
        //  The row height and the step width are the two things the mouse can
        //  zoom, so neither is a constant any more; these are the bounds they
        //  are clamped to, and the defaults a fresh install opens at.
        static constexpr int kRowH   = 14;   // the default row height: one semitone
        static constexpr int kMinRowH = 8;
        static constexpr int kMaxRowH = 40;
        static constexpr int kKeysW  = roll::Timeline::keys;
        static constexpr int kBarH   = 40;
        static constexpr int kRulerH = 20;   // the bar/beat strip above the grid
        static constexpr int kChipW  = 64;
        static constexpr int kBarW  = 14;    // one bar per axis: scroll + scale
        static constexpr int kTopGripH = 12; // the step-width bar's height (an overlay)
        static constexpr int kCornerW  = 36; // the both-axes block at its right end
        static constexpr int kLowestPitch = 0;
        static constexpr int kHighestPitch = 127;

        class Grid;

        // ---- the scrolling grid ---------------------------------------------
        class Grid : public juce::Component,
                     private juce::Timer
        {
        public:
            Grid (PianoRollPage& owner, ErraSynthAudioProcessor& proc)
                : owner_ (owner), proc_ (proc)
            {
                // The shortcuts live here, so the grid has to be able to hold
                // focus. It takes it on any press (see mouseDown) - a plugin's
                // window does not hand keys to a child unless the child asks.
                setWantsKeyboardFocus (true);

                //  The grid is one component painting the whole canvas - 95% of
                //  the page - and it paints it with plotBg, not pageBg. Nothing
                //  recorded that, so the designer answered `pageBg` for the
                //  entire roll: a click on the canvas recoloured the page and
                //  the canvas itself stayed exactly where it was. The notes and
                //  the key lane are drawn from this same rectangle, so they come
                //  along with the one click instead of needing three.
                ostheme::skinSlot (*this, osui::kPlotBg, 0);
            }

            void refresh();                    // re-size from the pattern, repaint
            bool editingPattern() const { return gestureValid_; }
            void retireGesture()
            {
                if (auditionPitch_ >= 0) audition (auditionPitch_, false);
                auditionPitch_ = -1;
                stopBlip();
                drag_ = Drag::none;
                dragIndex_ = drawStart_ = drawPitch_ = -1;
                gestureValid_ = false;
                moveOrigin_.clear();
                cloneOrigin_.clear();
                clonePlaced_.clear();
                clearSelection();
                marqueeBase_.clear();
                marquee_ = {};
                ghosts_.clear();
                repaint();
            }

            void setRowHeight (int h)
            {
                // Only an automatic overview can go below the manual zoom limit.
                h = juce::jlimit (1, kMaxRowH, h);
                if (h == rowH_)
                    return;
                rowH_ = h;
                refresh();
            }

            int rowHeight() const noexcept { return rowH_; }

            // A note's box, for the page: the inspector anchors itself on it.
            juce::Rectangle<int> rectOf (const errasynth::Note& n) const { return noteRect (n); }

            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseDrag (const juce::MouseEvent&) override;
            void mouseUp (const juce::MouseEvent&) override;
            void mouseMove (const juce::MouseEvent&) override;
            void mouseDoubleClick (const juce::MouseEvent&) override;
            void mouseWheelMove (const juce::MouseEvent&,
                                 const juce::MouseWheelDetails&) override;
            bool keyPressed (const juce::KeyPress&) override;

            // Ages the ghosts a removed note leaves behind, and stops once the
            // last one has gone - see noteVanished.
            void timerCallback() override;

            int  playheadX() const;
            int  playheadTick() const;

        private:
            // ---- geometry: ticks across, semitones down -----------------------
            //  The cell is gone, on purpose. A note is no longer required to sit
            //  inside one, so nothing here may round a position to a step - the
            //  only rounding in the file is the snap, and the user owns that.
            double tickAtX (int x) const noexcept
            {
                return owner_.timeline_.tickAtX (x);
            }

            int xForTick (double t) const noexcept
            {
                return owner_.timeline_.xForTick (t);
            }

            int pitchAtY (int y) const noexcept
            {
                return kHighestPitch - (y / juce::jmax (1, rowH_));
            }

            int yForPitch (int pitch) const noexcept
            {
                return (kHighestPitch - pitch) * rowH_;
            }

            // Where a note's box is, in this component's coordinates. Drawn at
            // the note's own start, not its swung position: swing is a playback
            // delay, and drawing it would put the note off the line it is
            // snapped to, which is the one thing the grid is for.
            juce::Rectangle<int> noteRect (const errasynth::Note& n) const
            {
                // Keep a subpixel attack at the very end visible inside the grid.
                const auto& timeline = owner_.timeline_;
                const int x = n.start >= timeline.ticks() ? timeline.fullWidth()
                    : juce::jmin (timeline.fullWidth() - 1, xForTick (n.start));
                const int end = juce::jmin (timeline.ticks(), n.start + juce::jmax (1, n.length));
                const int w = juce::jmax (1, xForTick (end) - x);
                return { x, yForPitch (n.pitch), w, juce::jmax (1, rowH_ - 1) };
            }

            // Where a note is *pressed*, which is deliberately not where it is
            // drawn. A sixteenth at a narrow zoom draws three pixels wide, and a
            // three-pixel target is one nobody can hit: the press lands on empty
            // space and places a stray note instead of grabbing the one under
            // the hand. So the hit box is padded out to a minimum width.
            //
            // Width only. Padding the height would make the rows above and below
            // ambiguous, and getting the pitch right matters more than making a
            // thin note easy to grab.
            juce::Rectangle<int> hitRect (const errasynth::Note& n) const
            {
                const auto r = noteRect (n);
                // A 12px pad could erase a dozen neighbours in an overview.
                if (owner_.timeline_.stepWidth() < 8.0) return r;
                const int grown = juce::jmax (0, 12 - r.getWidth());
                return r.expanded (grown / 2 + 2, 0);
            }

            int resizeGrip (int width) const noexcept
            {
                const int wanted = juce::jlimit (5, 24, int (owner_.timeline_.stepWidth() / 4));
                return width >= 2 * wanted ? juce::jmin (wanted, width / 3) : 0;
            }

            // The note under a point, searching from the top of the list down:
            // the note placed last is the one the user saw arrive, so it wins a
            // tie. -1 when there is none, which is what makes a click on empty
            // space a placement rather than a grab.
            int noteAt (juce::Point<int> p) const
            {
                if (p.x < kKeysW)
                    return -1;
                const auto& pat = proc_.notePattern();
                int nearest = -1, distance = 0;
                for (int i = pat.count - 1; i >= 0; --i)
                {
                    const auto& n = pat.notes[i];
                    if (! hitRect (n).contains (p)) continue;
                    // At overview scale, a neighbour's padding can cover
                    // the whole note. Prefer a real hit to padded targets.
                    const auto r = noteRect (n);
                    const int d = juce::jmax (0, r.getX() - p.x, p.x - r.getRight() + 1);
                    if (d == 0) return i;
                    if (nearest < 0 || d < distance) { nearest = i; distance = d; }
                }
                return nearest;
            }

            // ---- snapping -----------------------------------------------------
            //  The snap's quantum in ticks. The table is the divisors of 24 that
            //  every musical subdivision of a sixteenth is, and 0 in the last
            //  slot means "off" - which is a quantum of one tick, not of no
            //  snapping at all. That is the point of the tick model: with snap
            //  off a note lands exactly where the pointer was.
            int snapUnit() const
            {
                static const int kDivisor[6] = { 1, 2, 3, 4, 6, 0 };
                const int div = kDivisor[juce::jlimit (0, 5, UiSettings::get().rollSnap())];
                return div == 0 ? 1 : errasynth::NotePattern::kTicksPerStep / div;
            }

            int snapTick (double t, int q, bool endPoint = false) const
            {
                // An onset rounded to the loop end disappears on reload.
                // A sustain is allowed to reach or cross that boundary.
                const int limit = endPoint ? errasynth::NotePattern::kMaxTicks : owner_.timeline_.ticks() - 1;
                return juce::jlimit (0, limit / q, juce::roundToInt (t / q)) * q;
            }

            // Pitch snapping only happens with the scale-snap switch on, and
            // only when one note is being placed or moved: snapping a moved
            // selection note by note would fold a triad onto whatever pitches
            // the scale shares, which is not a transposition.
            int snapPitch (int p) const
            {
                if (! PianoRollPage::flag (UiSettings::rollScaleSnapBit))
                    return p;
                return roll::snapPitchToScale (p, UiSettings::get().rollScaleRoot(),
                                                  UiSettings::get().rollScaleType());
            }

            // ---- the one way a note is created --------------------------------
            //  One click, one sound: with the chord stamp on, this is a chord,
            //  with it off, a single note. Every creation path in the file goes
            //  through here, which is why the stamp cannot end up half applied.
            int placeNoteOrChord (int startTicks, int pitch, int lengthTicks, float velocity)
            {
                const int chord = UiSettings::get().rollChord();
                if (chord > 0)
                    return roll::stampChord (proc_.notePattern(), chord,
                                             startTicks, pitch, lengthTicks, velocity);

                errasynth::Note n;
                n.start    = startTicks;
                n.pitch    = pitch;
                n.length   = lengthTicks;
                n.velocity = velocity;
                return proc_.notePattern().place (n) ? 1 : 0;
            }

            // ---- selection ----------------------------------------------------
            //  Kept as note identities rather than as indices: every edit
            //  re-packs notes[], so an index taken before an edit points at a
            //  different note after it, and a selection that survives an edit is
            //  the whole point of having one.
            bool isSelected (const errasynth::NoteId& id) const
            {
                for (const auto& s : selection_)
                    if (s == id)
                        return true;
                return false;
            }

            void selectOnly (const errasynth::NoteId& id)
            {
                selection_.clear();
                selection_.push_back (id);
            }

            void toggleSelected (const errasynth::NoteId& id)
            {
                for (int i = 0; i < (int) selection_.size(); ++i)
                    if (selection_[i] == id)
                    {
                        selection_.erase (selection_.begin() + i);
                        return;
                    }
                selection_.push_back (id);
            }

            void clearSelection()                    { selection_.clear(); }
            void selectAll();
            void pruneSelection();
            int  selectedCount()                     { pruneSelection(); return (int) selection_.size(); }

            // ---- edits that span the selection --------------------------------
            // Removes the selection. `recordUndo` is false for the right-press
            // eraser, which files a single entry for the whole gesture at
            // mouseUp; every other caller is a one-shot and wants its own.
            void eraseSelection (bool recordUndo = true);
            // Every note the segment from `from` to `to` passes over. Returns
            // how many went, which is also "did anything change".
            int  eraseSwept (juce::Point<int> from, juce::Point<int> to);
            void beginMove (int index, const juce::MouseEvent& e);
            void applyMove  (const juce::MouseEvent& e);
            void copySelection (bool alsoErase);
            void pasteClipboard (int atTick);
            void duplicateSelection();
            void nudgeSelection (int dTicks, int dPitch);
            void applyMarquee();
            int  pasteTickUnderMouse() const;

            void paintKeys (juce::Graphics& g);
            void paintGrid (juce::Graphics& g);
            void paintNotes (juce::Graphics& g);
            void paintMarquee (juce::Graphics& g);

            PianoRollPage& owner_;
            ErraSynthAudioProcessor& proc_;

            enum class Drag { none, resize, audition, pan, clone, draw,
                              move, marquee, erase };
            Drag drag_ = Drag::none;
            int  dragIndex_ = -1;
            int  auditionPitch_ = -1;   // the gutter key being held, or -1
            // The eraser's own trail: where the pointer was on the previous
            // frame, so a stroke erases the line it drew rather than only the
            // points it happened to be sampled at (see eraseSwept).
            juce::Point<int> eraseLast_;

            // Notes that have just gone. The pattern has no memory of them by
            // the time the next frame paints, so a ghost carries the rectangle
            // it occupied and how long it has been fading. This is the whole of
            // the feedback a delete gets: one soft beat where the note was, so
            // the eye can follow what went instead of finding a hole.
            struct Ghost { juce::Rectangle<float> rect; float age = 0.0f; };
            std::vector<Ghost> ghosts_;
            static constexpr float  kGhostLife = 0.16f;
            static constexpr size_t kGhostMax  = 96;   // a sweep across a chord run
            void noteVanished (const errasynth::Note& n);

            // Shift+drag clones. The whole selection is captured at the press -
            // which for a single note is a selection of one, so the gesture is
            // uniform: the copies are the selection, the originals stay put.
            // The ids placed by the previous drag frame are kept so the next
            // frame can remove exactly those before re-placing, the same
            // rebuild-from-capture discipline the move uses.
            std::vector<errasynth::Note>       cloneOrigin_;
            std::vector<errasynth::NoteId>     clonePlaced_;
            int  drawStart_ = -1, drawPitch_ = -1;

            // A new note inherits the length of the last one the user finished -
            // FL behaviour, and the reason drawing a passage of long notes is
            // not "place, then resize" for every single one of them.
            int  lastLenTicks_ = errasynth::NotePattern::kDefaultNoteTicks;

            // Move: the selected notes are captured whole at the press and
            // rebuilt from that capture on every drag, so a move is always "the
            // original positions plus a delta" and can never accumulate.
            std::vector<errasynth::Note> moveOrigin_;
            int movePressTick_  = 0;
            int movePressPitch_ = 0;

            // The pattern as it lay when the current drag began. A drag rewrites
            // the pattern on every frame - a move reports a new position on each
            // mouseDrag - and an undo record per frame would bury the stack under
            // sixty entries for one gesture, so Ctrl+Z after a drag had to be
            // pressed sixty times to step back over it. The frames therefore
            // record nothing and file one entry at mouseUp, from this snapshot to
            // wherever the gesture settled. `valid` says a gesture is in flight:
            // it is set where a drag that will edit is armed, and cleared here.
            errasynth::NotePattern gestureBase_;
            bool gestureValid_ = false;

            // The selection itself. Identities, for the reason above - and the
            // one member every gesture in this class reads or writes.
            std::vector<errasynth::NoteId> selection_;

            // The rubber band, in this component's coordinates, and whatever was
            // selected before it started - Ctrl adds to that rather than
            // replacing it, which is what makes a second band an add.
            juce::Rectangle<int> marquee_;
            std::vector<errasynth::NoteId> marqueeBase_;

            // The copy buffer. Held relative to its own earliest note, so a
            // paste keeps the phrase's shape and not its address.
            std::vector<errasynth::Note> clipboard_;

            // Middle-drag (or Shift+right-drag) pans. The press point in this
            // component and the view position it was taken at are both kept, so
            // the pan is absolute rather than a sum of deltas that drift.
            juce::Point<int> panFrom_, panView_;

            int  rowH_  = kRowH;

            // Play a pitch the way the port's `note` command does - through the
            // engine's own keyboard state, what the audio thread reads.
            // MidiKeyboardState locks internally, so a message-thread call from a
            // mouse handler is safe.
            void audition (int pitch, bool on)
            {
                auto* keys = proc_.engine().getKeyboardState();
                if (keys == nullptr)
                    return;
                if (on) keys->noteOn  (1, pitch, 0.8f);
                else    keys->noteOff (1, pitch, 0.8f);
            }

            // ---- Alt escapes the snap ------------------------------------------
            //  FL: "hold Alt to temporarily set snap to none". The one modifier
            //  the tick model exists to honour - with it, a note lands exactly
            //  where the pointer was, which no step grid could express.
            int snapFor (const juce::MouseEvent& e, bool endPoint = false) const
            {
                return snapTick (tickAtX (e.x), e.mods.isAltDown() ? 1 : snapUnit(), endPoint);
            }

            // ---- the placement blip ---------------------------------------------
            //  FL sounds a note as it is placed and as its pitch changes under
            //  the drag, and without that the whole edit is silent - you draw
            //  blind and audition afterwards. A blip is a short noteOn with a
            //  timed noteOff; the pitch argument to the stop keeps a slow timer
            //  from strangling a blip that has since moved.
            void blip (int pitch)
            {
                if (pitch == blipPitch_)
                    return;
                stopBlip();
                audition (pitch, true);
                blipPitch_ = pitch;
                juce::Timer::callAfterDelay (110, [safe = juce::Component::SafePointer (this),
                                                    pitch]
                {
                    if (safe != nullptr)
                        safe->stopBlip (pitch);
                });
            }

            void stopBlip (int pitch = -1)
            {
                if (blipPitch_ < 0 || (pitch >= 0 && pitch != blipPitch_))
                    return;
                audition (blipPitch_, false);
                blipPitch_ = -1;
            }

            int blipPitch_ = -1;

            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Grid)
        };

        // ---- the MIDI export chip -------------------------------------------
        //  Drag it into a DAW, or click it to write the file and be told where
        //  it went. A custom component rather than a TextButton because a button
        //  swallows the drag gesture the OS drag is started from.
        class MidiChip : public juce::Component
        {
        public:
            explicit MidiChip (PianoRollPage& owner) : owner_ (owner) {}
            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseDrag (const juce::MouseEvent&) override;
            void mouseUp (const juce::MouseEvent&) override;
            void mouseEnter (const juce::MouseEvent&) override { hover_ = true;  repaint(); }
            void mouseExit  (const juce::MouseEvent&) override { hover_ = false; repaint(); }

        private:
            PianoRollPage& owner_;
            bool hover_ = false;
            bool dragged_ = false;
            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiChip)
        };

        // ---- a toolbar trigger ----------------------------------------------
        //  The skin's own button - the background is whatever
        //  LookAndFeel::drawButtonBackground draws for every other button on the
        //  page - with a hand-drawn glyph beside (or, when it carries no value,
        //  instead of) the label.
        //
        //  A subclass rather than a composition because TextButton's own
        //  paintButton centres its text, and these have to hold a glyph and a
        //  left-aligned value on one line - the value being the whole reason a
        //  trigger is on the bar instead of inside the list it opens.
        class TriggerButton : public juce::TextButton
        {
        public:
            explicit TriggerButton (const juce::String& name = {},
                                    roll::Glyph gl = roll::Glyph::none)
                : juce::TextButton (name), glyph_ (gl) {}

            void setGlyph (roll::Glyph gl) { glyph_ = gl; repaint(); }

        protected:
            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                getLookAndFeel().drawButtonBackground
                    (g, *this, findColour (juce::TextButton::buttonColourId), over, down);

                auto r = getLocalBounds().reduced (1);
                const juce::Colour ink = findColour (juce::TextButton::textColourOffId);
                const juce::String text = getButtonText();

                if (text.isEmpty() || getWidth() <= 34)
                {
                    roll::paintGlyph (g, glyph_, r.toFloat(), ink);
                    return;
                }

                roll::paintGlyph (g, glyph_, r.removeFromLeft (r.getHeight()).toFloat(), ink);

                g.setColour (ink);
                g.setFont (osui::valueFont (11.0f));
                g.drawFittedText (text, r.withTrimmedRight (5),
                                  juce::Justification::centredLeft, 1, .8f);
            }

        private:
            roll::Glyph glyph_ = roll::Glyph::none;
        };

        class ProjectPlay final : public juce::Button
        {
        public:
            ProjectPlay() : juce::Button ("Play PROJECT") {}

            // A host takeover between mouse-down and mouse-up must never
            // turn a click on STOP into a new PLAY request.
            void mouseDown (const juce::MouseEvent& e) override
            {
                playOnPress_ = ! getToggleState();
                juce::Button::mouseDown (e);
            }
            void mouseUp (const juce::MouseEvent& e) override
            {
                juce::Button::mouseUp (e);
                playOnPress_.reset();
            }
            bool wantsPlay() const { return playOnPress_.value_or (! getToggleState()); }

            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                ostheme::SectionScope scope (*this);
                const bool stop = getToggleState();
                auto face = juce::Colour (stop ? kDanger : kAccentOsc.base);
                if (! isEnabled()) face = kHeadingBg;
                else if (down) face = face.darker (.14f);
                else if (over) face = face.brighter (.09f);
                g.setColour (face);
                g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0, 1), 4.f);
                g.setColour (ostheme::inkOn (face, juce::Colours::white));
                const float y = getHeight() * .5f;
                if (stop) g.fillRect (12.f, y - 4.f, 8.f, 8.f);
                else
                {
                    juce::Path triangle;
                    triangle.addTriangle (12.f, y - 5.f, 12.f, y + 5.f, 21.f, y);
                    g.fillPath (triangle);
                }
                g.setFont (valueFont (12.f));
                g.drawText (stop ? "STOP" : "PLAY", getLocalBounds().withTrimmedLeft (27),
                            juce::Justification::centredLeft, false);
            }
        private:
            std::optional<bool> playOnPress_;
        };

        // ---- a scroll-and-zoom bar --------------------------------------------
        //  One bar per axis, doing both jobs: **drag the thumb to scroll, drag
        //  either end of it to change the scale.** FL's roll works exactly this
        //  way - the thing you drag is the thing you resize - which is why the
        //  page has two bars and not four: the scrollbar and the zoom handle are
        //  the same widget, and there is no second strip to hunt for.
        //
        //  When there is nothing to scroll the thumb fills the track and the whole
        //  bar becomes the zoom handle. That is the fit-to-width case the roll
        //  starts in, and it is why "drag the ends" is enough on its own.
        class RollBar : public juce::Component,
                        public juce::SettableTooltipClient
        {
        public:
            RollBar (PianoRollPage& owner, bool vertical, bool zoomable)
                : owner_ (owner), vertical_ (vertical), zoomable_ (zoomable)
            {
                setTooltip (vertical_ ? "Drag to scroll"
                                      : "Drag to scroll, drag an end to change the step width");
            }

            void paint (juce::Graphics& g) override
            {
                juce::Rectangle<int> track, thumb;
                geometry (track, thumb);

                //  Both colours are translucent on purpose, so this component must
                //  stay non-opaque: with setOpaque(true) JUCE composites them
                //  against a backing it assumes is already painted, and the bar
                //  comes out near-black. The stale-pixel problem that motivated the
                //  flag is solved by refresh() being called on every drag frame.
                g.setColour (kBody.withAlpha (0.12f));
                g.fillRect (getLocalBounds());
                g.fillRoundedRectangle (track.toFloat(), 3.0f);

                g.setColour (kAccentOsc.base.withAlpha (hot() ? 0.90f : 0.55f));
                g.fillRoundedRectangle (thumb.toFloat(), 3.0f);

                // A short darker mark at each end, so the bar itself says "you can
                // pull me from the ends" - no second widget, no legend. The
                // vertical bar has no ends to pull (the corner block owns the row
                // height), so it does not draw them and does not show a resize
                // cursor there either.
                if (zoomable_)
                {
                    g.setColour (kFieldBgDeep.withAlpha (0.55f));
                    if (vertical_)
                    {
                        g.fillRect (thumb.getX() + 3, thumb.getY() + 2, juce::jmax (1, thumb.getWidth() - 6), 1);
                        g.fillRect (thumb.getX() + 3, thumb.getBottom() - 3, juce::jmax (1, thumb.getWidth() - 6), 1);
                    }
                    else
                    {
                        g.fillRect (thumb.getX() + 2, thumb.getY() + 3, 1, juce::jmax (1, thumb.getHeight() - 6));
                        g.fillRect (thumb.getRight() - 3, thumb.getY() + 3, 1, juce::jmax (1, thumb.getHeight() - 6));
                    }
                }
            }

            // Called by the page whenever the view moves, the content resizes or
            // the scale changes. Cheap: it only repaints when the thumb moved.
            void refresh()
            {
                juce::Rectangle<int> track, thumb;
                geometry (track, thumb);
                if (track == lastTrack_ && thumb == lastThumb_)
                    return;
                lastTrack_ = track;
                lastThumb_ = thumb;
                repaint();
            }

            void mouseMove (const juce::MouseEvent& e) override
            {
                if (! hover_) { hover_ = true; repaint(); }

                // The cursor is the only thing that says which third of the bar is
                // which, so it is set on every move rather than on entry.
                switch (hit (e.getPosition()))
                {
                    case Grab::Low:
                    case Grab::High:
                        setMouseCursor (vertical_ ? juce::MouseCursor::UpDownResizeCursor
                                                  : juce::MouseCursor::LeftRightResizeCursor);
                        break;
                    case Grab::Thumb: setMouseCursor (juce::MouseCursor::DraggingHandCursor); break;
                    default:          setMouseCursor (juce::MouseCursor::NormalCursor);       break;
                }
            }

            void mouseExit (const juce::MouseEvent&) override
            {
                if (hover_) { hover_ = false; repaint(); }
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                grab_  = hit (e.getPosition());
                startView_ = owner_.viewport_.getViewPosition();

                // The window's two ends as fractions of the whole content: the
                // units this bar thinks in, and the two numbers a zoom has to keep
                // one of fixed.
                {
                    const int full = juce::jmax (1, vertical_ ? owner_.grid_->getHeight()
                                                              : owner_.grid_->getWidth());
                    const int pos  = vertical_ ? startView_.y : startView_.x;
                    const int vis  = vertical_ ? owner_.viewport_.getViewHeight()
                                               : owner_.viewport_.getViewWidth();
                    startLowF_  = (double) pos / (double) full;
                    startHighF_ = juce::jmin (1.0, (double) (pos + vis) / (double) full);
                }

                if (grab_ == Grab::Track)
                {
                    // A press on the track brings the thumb to the pointer, the way
                    // a scrollbar's track does.
                    juce::Rectangle<int> track, thumb;
                    geometry (track, thumb);
                    const int span = vertical_ ? track.getHeight() : track.getWidth();
                    const int len  = vertical_ ? thumb.getHeight() : thumb.getWidth();
                    const int p    = (vertical_ ? e.y - track.getY() : e.x - track.getX()) - len / 2;
                    scrollToFraction ((double) p / (double) juce::jmax (1, span - len));
                }
                repaint();
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (grab_ == Grab::Low || grab_ == Grab::High)
                {
                    zoomToPointer (e);
                }
                else if (grab_ == Grab::Thumb)
                {
                    scrollByPointer (e);
                }
            }

            void mouseUp (const juce::MouseEvent&) override
            {
                if (vertical_ && (grab_ == Grab::Low || grab_ == Grab::High))
                    owner_.commitRowHeight();
                grab_ = Grab::None;
                repaint();
            }

        private:
            enum class Grab { None, Low, High, Thumb, Track };

            bool hot() const { return hover_ || grab_ != Grab::None; }

            // Nothing to scroll: the thumb fills the track and the whole bar is
            // the zoom handle.
            bool fits() const
            {
                return vertical_ ? owner_.grid_->getHeight() <= owner_.viewport_.getViewHeight()
                                 : owner_.grid_->getWidth()  <= owner_.viewport_.getViewWidth();
            }

            void geometry (juce::Rectangle<int>& track, juce::Rectangle<int>& thumb) const
            {
                // No inset. The thumb fills the bar's whole thickness: with two
                // pixels of track showing above and below it, the thumb reads as a
                // small bar sitting inside a bigger one - which is exactly how it
                // was reported. The empty part of the track is still drawn, so the
                // scroll position is still visible.
                track = getLocalBounds();

                const int vis  = vertical_ ? owner_.viewport_.getViewHeight()
                                           : owner_.viewport_.getViewWidth();
                const int full = vertical_ ? owner_.grid_->getHeight()
                                           : owner_.grid_->getWidth();
                const int span = vertical_ ? track.getHeight() : track.getWidth();

                if (vis <= 0 || full <= 0 || span <= 0)
                {
                    thumb = track;
                    return;
                }

                const int len = juce::jlimit (juce::jmin (18, span), span,
                                              span * juce::jmin (vis, full) / juce::jmax (1, full));
                const int pos = vertical_ ? owner_.viewport_.getViewPosition().y
                                          : owner_.viewport_.getViewPosition().x;
                const int maxScroll = juce::jmax (1, full - vis);
                const int off = juce::jlimit (0, juce::jmax (0, span - len),
                                              (span - len) * pos / maxScroll);

                thumb = vertical_
                            ? juce::Rectangle<int> (track.getX(), track.getY() + off, track.getWidth(), len)
                            : juce::Rectangle<int> (track.getX() + off, track.getY(), len, track.getHeight());
            }

            int nubSize (juce::Rectangle<int> thumb) const
            {
                const int len = vertical_ ? thumb.getHeight() : thumb.getWidth();
                return juce::jmin (10, len / 3);
            }

            Grab hit (juce::Point<int> p) const
            {
                juce::Rectangle<int> track, thumb;
                geometry (track, thumb);

                if (! track.contains (p))
                    return Grab::None;

                // The row bar scrolls and nothing else: its ends are not handles,
                // so a press anywhere on the thumb is a drag.
                if (! zoomable_)
                    return thumb.contains (p) ? Grab::Thumb : Grab::Track;

                // With nothing to scroll there is no middle to grab, so the whole
                // bar is the zoom - and that is the state the roll starts in.
                if (fits())
                    return p.x < thumb.getCentreX() ? Grab::Low : Grab::High;

                if (! thumb.contains (p))
                    return Grab::Track;

                const int nub = nubSize (thumb);
                if (nub <= 0)
                    return Grab::Thumb;

                return vertical_ ? (p.y < thumb.getY() + nub ? Grab::Low
                                  : p.y >= thumb.getBottom() - nub ? Grab::High : Grab::Thumb)
                                 : (p.x < thumb.getX() + nub ? Grab::Low
                                  : p.x >= thumb.getRight() - nub ? Grab::High : Grab::Thumb);
            }

            void scrollToFraction (double f)
            {
                juce::Rectangle<int> track, thumb;
                geometry (track, thumb);
                const int full = vertical_ ? owner_.grid_->getHeight() : owner_.grid_->getWidth();
                const int vis  = vertical_ ? owner_.viewport_.getViewHeight()
                                           : owner_.viewport_.getViewWidth();
                const int target = juce::roundToInt (juce::jmax (0, full - vis) * juce::jlimit (0.0, 1.0, f));

                if (vertical_)
                    owner_.viewport_.setViewPosition (startView_.x, target);
                else
                    owner_.viewport_.setViewPosition (target, startView_.y);

                refresh();
            }

            //  One pixel of bar is one pixel of the pattern: the end of the thumb
            //  goes exactly where the pointer is put, and the scale follows from
            //  the window that leaves behind. A rate mapping - two pixels of hand
            //  per pixel of step - is what made the first version feel detached
            //  from the hand.
            void zoomToPointer (const juce::MouseEvent& e)
            {
                juce::Rectangle<int> track, thumb;
                geometry (track, thumb);

                const int span = juce::jmax (1, vertical_ ? track.getHeight() : track.getWidth());
                const int delta = vertical_ ? e.getDistanceFromDragStartY() : e.getDistanceFromDragStartX();
                const double f = (grab_ == Grab::High ? startHighF_ : startLowF_) + double (delta) / span;

                // The other end stays put: dragging the right end pulls the right
                // end, not the whole window.
                const double kMinVisF = vertical_ ? 0.05
                    : double (owner_.viewport_.getViewWidth()) / owner_.timeline_.maxFullWidth();
                double low  = startLowF_;
                double high = startHighF_;

                if (grab_ == Grab::High)
                    high = juce::jmin (1.0, juce::jmax (low + kMinVisF, f));
                else
                    low  = juce::jmax (0.0, juce::jmin (high - kMinVisF, f));

                const double visF = juce::jmax (kMinVisF, high - low);

                if (vertical_)
                {
                    // The pitch axis is measured in rows, so the visible fraction
                    // says how many of them are on screen.
                    const int rows = kHighestPitch - kLowestPitch + 1;
                    const int visH = juce::jmax (1, owner_.viewport_.getViewHeight());
                    const int newH = juce::jlimit (kMinRowH, kMaxRowH,
                                                   juce::roundToInt ((double) visH / (visF * (double) rows)));

                    owner_.framedY_ = -1;
                    owner_.manualRowH_ = newH;
                    owner_.grid_->setRowHeight (newH);
                    owner_.refreshRuler();

                    const double realH = (double) rows * (double) newH;
                    owner_.viewport_.setViewPosition (owner_.viewport_.getViewPosition().x,
                                                      juce::roundToInt (low * realH));
                }
                else
                {
                    const int visW  = juce::jmax (1, owner_.viewport_.getViewWidth());
                    owner_.timeline_.zoomToWidth (juce::roundToInt (visW / visF));
                    owner_.applyCellWidth();
                    owner_.viewport_.setViewPosition (juce::roundToInt (low * owner_.timeline_.fullWidth()),
                                                      owner_.viewport_.getViewPosition().y);
                }

                refresh();     // the thumb moved: repaint all of it, not just the damage
            }

            //  The same 1:1 rule for the body: the thumb stays under the hand.
            void scrollByPointer (const juce::MouseEvent& e)
            {
                juce::Rectangle<int> track, thumb;
                geometry (track, thumb);

                const int travel = vertical_ ? track.getHeight() - thumb.getHeight()
                                             : track.getWidth() - thumb.getWidth();
                const int delta = vertical_ ? e.getDistanceFromDragStartY() : e.getDistanceFromDragStartX();
                // The thumb has a minimum pixel size even when < 5% is visible.
                const double range = 1.0 - (startHighF_ - startLowF_);
                if (range > 0.0 && travel > 0)
                    scrollToFraction (startLowF_ / range + double (delta) / travel);
            }

            PianoRollPage& owner_;
            const bool vertical_;
            const bool zoomable_;      // the row bar scrolls only
            Grab  grab_ = Grab::None;
            double startLowF_ = 0.0, startHighF_ = 1.0;
            juce::Point<int> startView_;
            juce::Rectangle<int> lastTrack_, lastThumb_;
            bool  hover_ = false;

            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RollBar)
        };

        //  The corner block at the right end of the top bar. It is a plain
        //  vertical handle now: the bar underneath it already owns the step
        //  width, and two widgets changing the same number is one too many.
        class Grip : public juce::Component,
                     public juce::SettableTooltipClient
        {
        public:
            explicit Grip (PianoRollPage& owner) : owner_ (owner)
            {
                setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
                setTooltip ("Drag up or down to change the row height");
            }

            void paint (juce::Graphics&) override;

            void mouseDown (const juce::MouseEvent&) override
            {
                startH_ = owner_.grid_->rowHeight();
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                // One pixel of hand per pixel of row height, and **up is bigger**:
                // the block sits above the grid, so pulling it up is pulling the
                // rows open and pushing it down is squeezing them shut. A rate
                // here reads as the handle sliding away from the pointer, which is
                // the complaint the bars already earned once.
                owner_.dragRowHeight (startH_ - e.getDistanceFromDragStartY());
            }

            void mouseUp (const juce::MouseEvent&) override { owner_.commitRowHeight(); }

            void mouseEnter (const juce::MouseEvent&) override { hover_ = true;  repaint(); }
            void mouseExit  (const juce::MouseEvent&) override { hover_ = false; repaint(); }

        private:
            PianoRollPage& owner_;
            int  startH_ = kRowH;
            bool hover_ = false;

            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Grip)
        };

        // ---- the settings sheet ---------------------------------------------
        //  FL keeps the piano roll's display switches in the roll's own menu,
        //  and that shape is the reason: a dozen of them would either triple the
        //  width of the toolbar or become a permanent row of buttons for things
        //  nobody touches twice. One trigger, one sheet, grouped the way FL
        //  groups them (note display / grid / keyboard / view).
        class SettingsSheet : public juce::Component
        {
        public:
            explicit SettingsSheet (PianoRollPage& owner) : owner_ (owner) {}

            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseMove (const juce::MouseEvent&) override;
            void mouseExit (const juce::MouseEvent&) override { hover_ = -1; repaint(); }

            static int totalHeight();

            static constexpr int kRowH  = 24;
            static constexpr int kHeadH = 26;
            static constexpr int kPad   = 6;
            static constexpr int kW     = 236;

        private:
            int rowAt (juce::Point<int> p) const;

            PianoRollPage& owner_;
            int hover_ = -1;

            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsSheet)
        };

        // A full-page transparent layer under the sheet: a click anywhere that
        // is not a row dismisses it. The page's own children never have to learn
        // the sheet exists, which is what keeps this out of every mouse handler
        // in the file.
        class Dismisser : public juce::Component
        {
        public:
            explicit Dismisser (PianoRollPage& owner) : owner_ (owner) {}
            void mouseDown (const juce::MouseEvent&) override
            {
                owner_.showSettings (false);
                owner_.closeDropMenu();
            }

        private:
            PianoRollPage& owner_;
            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Dismisser)
        };

        // ---- the toolbar dropdown --------------------------------------------
        //  FL's snap, chord stamp and scale are toolbar dropdowns, and this is
        //  that shape: one trigger button, one floating list, a mark on the
        //  entry that is current. Drawn like the settings sheet rather than a
        //  system menu, because it is part of this page - and unlike a
        //  cycle-in-place row, a list shows what the other choices are.
        class DropMenu : public juce::Component
        {
        public:
            // `heading` is a caption row, `toggle` draws a box rather than a
            // dot (so a switch is not mistaken for one of a set), and `submenu`
            // draws the chevron that says this row leads to another list. The
            // ids are the caller's, including the ones that mean "go a level
            // deeper" - the menu itself has no idea there are levels.
            struct Item
            {
                int          id      = 0;
                juce::String label;
                bool         checked = false;
                bool         heading = false;
                bool         toggle  = false;
                bool         submenu = false;
            };

            explicit DropMenu (PianoRollPage& owner) : owner_ (owner) {}

            // Sizes to the list (in `columns` row-major columns) and shows.
            // `rowsHint` pins the number of rows before a second column starts
            // (column-major): the grid menu uses it so the length list fills
            // its own column and the swing list sits beside it. 0 = balanced.
            void openList (std::vector<Item> items, int columns, int rowsHint = 0);

            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseMove (const juce::MouseEvent&) override;
            void mouseExit (const juce::MouseEvent&) override { hover_ = -1; repaint(); }

            std::function<void (int)> onPick;

        private:
            int               itemAt (juce::Point<int> p) const;
            juce::Rectangle<int> itemRect (int i) const;

            PianoRollPage&    owner_;
            std::vector<Item> items_;
            int columns_ = 1;
            int rows_    = 1;
            int hover_   = -1;

            static constexpr int kRowH = 22;
            static constexpr int kColW = 152;
            static constexpr int kPad  = 6;

            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DropMenu)
        };

        // ---- page internals --------------------------------------------------
        bool syncHistory();
        void recordCurrentPattern();
        void pushEdit (bool recordUndo = true, bool restoring = false);
        // The ruler was clicked: put the pattern's playhead at that tick. Does
        // nothing with a host, where the transport belongs to the host.
        void locateTo (int tick);
        // One undo record for a whole drag, from the pattern it started with.
        // See the note on Grid::gestureBase_.
        void pushEditGesture (const errasynth::NotePattern& before);
        void undoPattern();                     // Ctrl+Z - restore the previous edit
        void redoPattern();                      // Ctrl+Y - take a restore back
        void applyCellWidth();                 // derive the step width and re-lay the grid
        void followPlayhead (int x);            // page the view along while playing
        bool setPatternLength (int steps, bool resetSwing = false);
        void setSwing (float amount);
        void clearPattern();
        void updateButtons();
        void setProjectRunning (bool play);
        void updateProjectPlay();
        bool projectRolling() const
        {
            return proc_.projectPreviewActive() || (proc_.legacyPatternMix() && proc_.transportPlaying());
        }
        juce::String projectSource() const
        {
            const bool preview = proc_.projectPreviewActive();
            juce::String label = preview ? "PREVIEW" : proc_.legacyPatternMix() ? "LEGACY MIX"
                                        : proc_.hostClockAvailable() ? "HOST ONLY" : "";
            if (const int n = proc_.notePattern().wheel.count)
            {
                if (preview)
                {
                    // Preserve the active source first. Collapse the lane
                    // details to fit the actual font and available space.
                    const auto fits = [this] (const juce::String& text)
                    {
                        return juce::GlyphArrangement::getStringWidthInt (readout_.getFont(), text)
                            <= readout_.getWidth() - readout_.getBorderSize().getLeftAndRight();
                    };
                    const auto lane = label + " CC1";
                    const auto points = lane + " " + juce::String (n);
                    if (proc_.projectWheelManual())
                    {
                        if (fits (points + " (manual)")) return points + " (manual)";
                        if (fits (lane + " manual")) return lane + " manual";
                    }
                    if (fits (points)) return points;
                    return fits (lane) ? lane : label;
                }
                label << (label.isEmpty() ? "CC1 " : "  CC1 ") << n;
                if (proc_.projectWheelManual()) label << " (manual)";
            }
            return label;
        }
        void updateReadout();
        void dragReadout (const errasynth::Note* n);  // live info while a note is held
        void edgeScrollIfNear (juce::Point<int> p);   // pointer at the rim: page the view

        // The five FL-style toolbar dropdowns: the snap, the chord stamp, the
        // scale, the grid's own two numbers, and the overflow.
        //  0 snap, 1 stamp, 2 scale, 3 grid, 4 more.
        // `force` re-lists the same menu without the toggle-closed behaviour,
        // which is what a row that must stay open needs - a switch it flipped,
        // or a level it stepped into.
        void openDropMenu (int which, bool force = false);
        void closeDropMenu()                   { drop_.setVisible (false); }
        bool dropMenuOpen() const              { return drop_.isVisible(); }

        // The ids that mean something other than "a value in one of the tables".
        // Both the list and the handler reach for them, so they are named once.
        static constexpr int   kStampFamilyBase = 1000;
        static constexpr int   kStampBack       = 1099;
        // The pattern length in the words a musician uses: whole bars where it is
        // whole bars ("2 bars" reads; "32 steps" has to be divided in your head),
        // steps where it is not.
        static juce::String lenLabel (int steps)
        {
            constexpr int perBar = errasynth::NotePattern::kBeatsPerBar
                                 * errasynth::NotePattern::kStepsPerBeat;

            if (steps % perBar != 0)
                return juce::String (steps) + " steps";

            const int bars = steps / perBar;
            return juce::String (bars) + (bars == 1 ? " bar" : " bars");
        }

        static constexpr int   kGridLenBase     = 1100;
        static constexpr int   kGridSwingBase   = 1120;
        static constexpr int   kMoreClear       = 1200;
        static constexpr int   kMoreReset       = 1201;
        // Only ever listed when no host is driving the pattern - see openDropMenu.
        static constexpr int   kMoreClock       = 1202;
        static constexpr int   kMoreClearWheel  = 1203;
        // The two rows of choices the length and swing buttons used to be, kept
        // as data because the menu builds itself from them.
        //  Eight: half a bar, then 1 / 2 / 4 / 8 / 16 / 32 / 64. The menu lays
        //  them out in two columns (length on the left, swing on the right), so
        //  the page-height limit that used to cap the single-column list at
        //  twelve rows no longer bites: 9 rows either way.
        static constexpr int   kGridLenCount    = 8;
        static constexpr int   kGridLens [kGridLenCount]   { 8, 16, 32, 64, 128, 256, 512, 1024 };
        static constexpr int   kGridSwingCount  = 4;
        static constexpr float kGridSwings [kGridSwingCount] { 0.0f, 0.25f, 0.5f, 0.75f };

        // The ruler and the inspector. The ruler is re-told the grid's numbers
        // whenever any of them move; the inspector is opened by a double-click
        // and closed by anything else the user does.
        void rulerScrolled();                  // the viewport moved - keep them together
        void refreshRuler();                   // metrics changed - re-tell the ruler
        void frameProjectRows();
        void zoomCellWidth (int direction, int anchorX);
        // The row height has no wheel step any more: the grip at the right edge
        // drags it to a position, so this takes the target rather than a step.
        // It keeps the pitch under `anchorY` (grid coordinates) where it is.
        void setRowHeightAnchored (int h, int anchorY);
        void dragRowHeight (int h);            // from the right grip, anchored at the top
        void commitRowHeight();                // remember it once the drag ends
        void openInspectorFor (const errasynth::NoteId& id);
        void closeInspector();
        void syncInspector();                  // re-read the note the box is on
        void detectScaleFromPattern();         // the sheet's "detect" row

        // Writes the pattern to a .mid under MIDI\. Returns a File that
        // does not exist when it failed; `whyNot` then says why.
        juce::File writeMidiFile (juce::String& whyNot) const;
        void exportMidiAndDrag();
        //  Clicking the chip asks where the file goes. It used to write a
        //  timestamped name into the app's own folder and then print the path
        //  across the status line: the same one click, except the answer arrived
        //  as ninety characters of grey text about a place the user never chose.
        void exportMidiWithDialog();

        // The one place a trigger's colours are set. The lit state is "this
        // trigger's list is open" - the same convention the sheet uses, so every
        // trigger reads alike whether it carries a value or a glyph alone.
        static void dress (juce::TextButton& b, bool on);

        // The sheet reads these on every paint rather than caching them: they
        // are three reads behind an inline, and a cached copy would be one more
        // thing able to disagree with the file the sheet just wrote.
        static bool flag (UiSettings::RollFlag f);
        static float contrastGain();
        static juce::String contrastName (int v);
        static juce::String keyLabelName (int v);
        static juce::String noteName (int pitch);   // one author for the spelling of a pitch
        static juce::String snapName (int v);       // ... and for what each snap means
        static juce::String scaleRootName (int v);
        static juce::String scaleTypeName (int v);
        static juce::String chordName (int v);

        // The short forms, for the toolbar buttons only. A trigger has to carry
        // its own name and its current value on one line, and "SCALE major
        // pentatonic" is not a label - so the menus keep the full names and the
        // buttons use these. Index-aligned with the tables in PianoRollParts.h.
        static juce::String snapShort (int v);
        static juce::String scaleShort (int v);
        static juce::String chordShort (int v);

        ErraSynthAudioProcessor& proc_;

        PresetDemoRoll demo_;
        juce::TextButton demoTab_ { "DEMO" }, projectTab_ { "PROJECT" };
        void displayDemo (bool show);

        // The grid scrolls inside a Viewport; the ruler above it has to follow
        // horizontally or the bar numbers slide out from under the notes. One
        // override is the whole of that coupling.
        class RollViewport : public juce::Viewport
        {
        public:
            explicit RollViewport (PianoRollPage& owner) : owner_ (owner) {}
            void visibleAreaChanged (const juce::Rectangle<int>&) override
            {
                owner_.rulerScrolled();
            }
        private:
            PianoRollPage& owner_;
            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RollViewport)
        };

        roll::Timeline timeline_;
        RollViewport   viewport_ { *this };
        std::unique_ptr<Grid> grid_;
        roll::Ruler    ruler_;
        MidiChip chip_;
        ProjectDemoSave::Action saveProject_ { juce::String::fromUTF8 ("Save preset + MIDI…") };
        ProjectDemoSave savePrompt_ { proc_ };
        DemoProjectCopy copyPrompt_ { proc_ };
        //  Two bars, not four: each one scrolls and scales, and the corner block
        //  at the top right still drags both axes at once.
        RollBar  rowBar_     { *this, true,  false };   // scroll only
        RollBar  topBar_     { *this, false, true };    // scroll + step width
        Grip     cornerGrip_ { *this };                 // row height
        SettingsSheet sheet_;
        Dismisser     dismisser_;
        DropMenu      drop_;
        roll::NoteInspector inspector_;

        // PLAY auditions the project without changing the host's transport
        // or the stored HOST ONLY / LEGACY MIX routing.
        ProjectPlay projectPlay_;
        juce::String playHint_;

        // Four of these carry a value and two do not, which is exactly the
        // split: the value ones hold a glyph and their current value, the others
        // a glyph alone. Snap lives on FL's own toolbar too - it is the one
        // setting an edit session touches a dozen times, and a setting that
        // takes two clicks to reach does not get reached at all.
        TriggerButton gridBtn_  { "GRID",  roll::Glyph::grid };
        TriggerButton snapBtn_  { "SNAP",  roll::Glyph::snap };
        TriggerButton stampBtn_ { "STAMP", roll::Glyph::stamp };
        TriggerButton scaleBtn_ { "SCALE", roll::Glyph::scale };
        TriggerButton set_      { "",      roll::Glyph::sliders };
        TriggerButton moreBtn_  { "",      roll::Glyph::dots };
        // Which family the stamp menu is showing, or -1 for its top level. Nine
        // teen chords in one list is a menu nobody reads to the end, so they are
        // three short lists behind three rows - which is FL's own split of them.
        int stampFamily_ = -1;
        juce::Label      readout_;
        juce::Label      hint_;

        // The save dialog, kept alive while it is open - launchAsync does not
        // own it, and a FileChooser destroyed mid-launch takes the dialog with it.
        std::unique_ptr<juce::FileChooser> chooser_;

        juce::uint32 lastRev_ = 0xffffffffu;
        juce::uint32 historyRev_ = 0;
        bool publishing_ = false;
        bool pendingDrag_ = false;
        int   lastPlayX_ = -1;
        // The undo stack holds the pattern's own history, newest on top and
        // the state the page opened with at the bottom. Redo is what an undo
        // took off, and any new edit empties it - the FL contract. Snapshots
        // are the whole POD, compared by serialised form, so an edit that ends
        // where it started leaves no ghost entry behind.
        std::vector<errasynth::NotePattern> undoStack_;
        std::vector<errasynth::NotePattern> redoStack_;
        // The readout's idle text (now empty - the toolbar states the settings),
        // kept as a member so a drag can append live info to it without
        // rebuilding the whole line forty times a second.
        juce::String    baseReadout_;
        // Which dropdown is open, so a second click on the same button toggles
        // it closed rather than stacking two panels.
        int   dropOwner_ = -1;
        int   manualRowH_  = 0;
        int   framedY_ = 0; // -1 once the user has taken over the pitch view
        // Which note the inspector is on. An identity rather than an index for
        // the same reason the selection is: editing the note may move it.
        errasynth::NoteId inspectorId_ {};

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoRollPage)
    };

    // ========================================================================
    //  implementation
    // ========================================================================
    inline PianoRollPage::PianoRollPage (ErraSynthAudioProcessor& p, std::shared_ptr<DemoTransport> transport)
        : proc_ (p), demo_ (p, std::move (transport)), chip_ (*this), sheet_ (*this), dismisser_ (*this), drop_ (*this)
    {
        // The grid scrolls both ways: pitches down (always more than fit), steps
        // across (not at 32 steps in this width, but the Viewport is what keeps
        // that true if the pattern ceiling ever grows).
        viewport_.setScrollBarsShown (true, true);
        viewport_.setScrollBarThickness (10);
        grid_ = std::make_unique<Grid> (*this, proc_);
        viewport_.setViewedComponent (grid_.get(), false);
        addAndMakeVisible (viewport_);
        addAndMakeVisible (ruler_);

        // The bars are overlays and are added last so they sit above the bar and
        // the ruler they sit between - the z-order is what makes them free.
        addAndMakeVisible (rowBar_);
        addAndMakeVisible (topBar_);
        addAndMakeVisible (cornerGrip_);

        // The viewport's own scrollbars are off: the two RollBars above *are* the
        // scrollbars now, and drawing both would put two bars on each axis - which
        // is exactly what a reader of this page should not have to tell apart.
        //
        // The four-argument form is not a detail. The two-argument one carries the
        // "allow" flags over from "show", so hiding the bars also made
        // Viewport::useMouseWheelMoveIfNeeded() refuse every wheel - which is why
        // the wheel over the grid did nothing at all.
        viewport_.setScrollBarsShown (false, false, true, true);

        // Row height is a preference. Horizontal zoom belongs to this phrase
        // and editor only, never to a pixel width saved by another project.
        manualRowH_  = UiSettings::get().rollRowHeight();

        // The ruler is the playhead's control: click it and the pattern starts
        // from there. It reports a tick; whether anything comes of it is the
        // page's answer (see locateTo).
        ruler_.onLocate = [this] (int tick) { locateTo (tick); };

        // The inspector reads and writes through three hooks, so it never learns
        // what a NotePattern is - which is why it can be a standalone component
        // at all. `write` removes and re-places because the identity is the
        // (start, pitch) pair, and both of those are editable here.
        addChildComponent (inspector_);
        inspector_.read = [this] () -> roll::NoteInspector::Target
        {
            roll::NoteInspector::Target t;
            auto& pat = proc_.notePattern();
            const int at = pat.indexOf (inspectorId_);
            if (at < 0)
                return t;                          // valid stays false: the box closes
            t.start    = pat.notes[at].start;
            t.pitch    = pat.notes[at].pitch;
            t.length   = pat.notes[at].length;
            t.velocity = pat.notes[at].velocity;
            t.valid    = true;
            return t;
        };
        inspector_.write = [this] (const roll::NoteInspector::Target& t)
        {
            if (syncHistory() || ! inspector_.isVisible()) return;
            auto& pat = proc_.notePattern();
            const int at = pat.indexOf (inspectorId_);
            if (at < 0)
                return;
            errasynth::Note n = pat.notes[at];
            n.start    = t.start;
            n.pitch    = t.pitch;
            n.length   = t.length;
            n.velocity = t.velocity;
            if (n == pat.notes[at]) return;
            pat.removeId (inspectorId_);
            if (pat.place (n))
                inspectorId_ = errasynth::idOf (n);
            pushEdit();
            syncInspector();
        };
        inspector_.erase = [this]
        {
            if (syncHistory() || ! inspector_.isVisible()) return;
            proc_.notePattern().removeId (inspectorId_);
            inspectorId_ = {};
            closeInspector();
            pushEdit();
        };
        inspector_.close = [this] { closeInspector(); };

        for (auto* b : { &gridBtn_, &snapBtn_, &stampBtn_, &scaleBtn_, &set_, &moreBtn_ })
        {
            dress (*b, false);
            addAndMakeVisible (*b);
        }

        set_.setTooltip ("Display options for the grid");
        set_.onClick = [this] { showSettings (! settingsOpen()); };

        // The dropdowns. FL keeps snap on the toolbar because it is the one
        // setting a session keeps coming back to; stamp and scale are the two
        // settings that change what the next click does, which is exactly the
        // kind of thing that must be visible before you click.
        gridBtn_.setTooltip ("How long the pattern is and how far it swings");
        gridBtn_.onClick = [this] { openDropMenu (3); };

#if JUCE_MAC
        snapBtn_.setTooltip ("Option-drag bypasses snap. Command-click adds a note to the selection. Control-click inspects it.");
#else
        snapBtn_.setTooltip ("Where notes land. Hold Alt while dragging to place free of the snap.");
#endif
        snapBtn_.onClick = [this] { openDropMenu (0); };

        stampBtn_.setTooltip ("What a click places: a single note, or a whole chord");
        stampBtn_.onClick = [this] { openDropMenu (1); };

        scaleBtn_.setTooltip ("Scale highlighting and snapping");
        scaleBtn_.onClick = [this] { openDropMenu (2); };

        moreBtn_.setComponentID ("rollMore");
        moreBtn_.setTooltip ("Actions on the whole pattern");
        moreBtn_.onClick = [this] { openDropMenu (4); };
        projectPlay_.setComponentID ("rollProjectPlay");
        projectPlay_.setWantsKeyboardFocus (false);
        projectPlay_.setMouseClickGrabsKeyboardFocus (false);
        projectPlay_.setMouseCursor (juce::MouseCursor::PointingHandCursor);
        projectPlay_.setTooltip ("Play PROJECT while the host is stopped. Starting the host ends the preview.");
        projectPlay_.onClick = [this]
        {
            if (! isVisible() || ! projectPlay_.isVisible() || ! projectPlay_.isEnabled()
                || copyPrompt_.isVisible() || savePrompt_.isVisible()) return;
            setProjectRunning (projectPlay_.wantsPlay());
        };
        addAndMakeVisible (projectPlay_);
        addAndMakeVisible (chip_);
        saveProject_.setComponentID ("rollProjectSave");
        saveProject_.setWantsKeyboardFocus (false);
        saveProject_.setTooltip ("Save a new .errasynth preset with your PROJECT notes as its DEMO.");
        saveProject_.onClick = [this]
        {
            if (demo_.isVisible()) return;
            closeInspector();
            closeDropMenu();
            showSettings (false);
            savePrompt_.open();
        };
        addAndMakeVisible (saveProject_);
        addChildComponent (savePrompt_);

        // Both start hidden: the sheet joins the layout only when SET opens it.
        // The dismiss layer sits under the sheet so the sheet stays clickable,
        // and over everything else so a click anywhere else closes it.
        addChildComponent (sheet_);
        addChildComponent (drop_);
        addChildComponent (dismisser_);

        readout_.setFont (osui::valueFont (12.5f));
        readout_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (readout_);

        hint_.setFont (osui::valueFont (11.0f));
        hint_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (hint_);

        addChildComponent (demo_);
        addChildComponent (copyPrompt_);
        demo_.onCopy = [this] (auto snapshot)
        {
            if (! demo_.isVisible() || savePrompt_.isVisible()) return;
            syncHistory();
            copyPrompt_.open (std::move (snapshot));
        };
        copyPrompt_.onExport = [this] (auto snapshot)
        {
            if (demo_.isVisible()) demo_.saveOriginal (std::move (snapshot));
        };
        auto copyDemo = [this] (auto snapshot, bool withWheel)
        {
            if (! demo_.isVisible() || ! snapshot || snapshot != proc_.presetDemo()) return;
            auto target = snapshot->pattern;
            if (withWheel && snapshot->projectWheel (target.wheel) != errasynth::PresetDemo::WheelCopy::available) return;
            syncHistory();
            demo_.stopPreview();
            grid_->retireGesture();
            timeline_.fit();
            const auto before = proc_.notePattern();
            if (before.toString() != target.toString())
            {
                proc_.notePattern() = target;
                pushEditGesture (before);
            }
            if (snapshot != proc_.presetDemo()) return;
            displayDemo (false);
            frameProjectRows();
            if (isShowing()) grid_->grabKeyboardFocus();
        };
        copyPrompt_.onConfirmed = [copyDemo] (auto snapshot) { copyDemo (snapshot, false); };
        copyPrompt_.onWheel = [copyDemo] (auto snapshot) { copyDemo (snapshot, true); };
        addChildComponent (demoTab_);
        addChildComponent (projectTab_);
        demoTab_.setComponentID ("rollDemoTab");
        projectTab_.setComponentID ("rollProjectTab");
        demoTab_.setTooltip ("View the preset's MIDI example. It does not replace project notes.");
        projectTab_.setTooltip ("Edit your project notes. The preset example stays separate.");
        demoTab_.onClick = [this] { displayDemo (true); };
        projectTab_.onClick = [this]
        {
            demo_.stopPreview();
            displayDemo (false);
        };
        refreshSkinColours();
        lastRev_ = proc_.notePatternRevision();
        historyRev_ = proc_.patternHistoryRevision();
        undoStack_.push_back (proc_.notePattern());   // the bottom of the undo trail
        applyCellWidth();
        updateButtons();
        updateReadout();

        if (demo_.refresh()) displayDemo (true);
    }

    inline void PianoRollPage::displayDemo (bool show)
    {
        syncHistory();
        show = show && demo_.available();
        if (show)
        {
            closeDropMenu();
            showSettings (false);
            closeInspector();
        }
        // Remove the editable viewport from hit testing and keyboard focus.
        // Its selection, scroll position and undo stacks remain intact.
        juce::Component* project[] = { &viewport_, &ruler_, &rowBar_, &topBar_, &cornerGrip_,
            &projectPlay_, &gridBtn_, &snapBtn_, &stampBtn_, &scaleBtn_, &set_, &moreBtn_, &chip_, &readout_, &hint_ };
        for (auto* item : project) item->setVisible (! show);
        saveProject_.setVisible (! show);
        demo_.setVisible (show);
        demoTab_.setVisible (demo_.available());
        projectTab_.setVisible (demo_.available());
        dress (demoTab_, show);
        dress (projectTab_, ! show);
        if (! show) updateProjectPlay();
        if (show)
        {
            demo_.poll();
            if (isShowing() && hasKeyboardFocus (true)) demo_.grabKeyboardFocus();
        }
        resized();
        repaint();
    }

    inline void PianoRollPage::refreshSkinColours()
    {
        ostheme::skinColour (readout_, juce::Label::textColourId, kHeadingText);
        ostheme::skinColour (hint_,    juce::Label::textColourId, kOffText);
        for (auto* b : { &gridBtn_, &snapBtn_, &stampBtn_, &scaleBtn_, &set_, &moreBtn_ })
            dress (*b, false);
        updateButtons();
        dress (demoTab_, demo_.isVisible());
        dress (projectTab_, ! demo_.isVisible());
        projectPlay_.repaint();
        saveProject_.repaint();
        savePrompt_.refreshColours();
        copyPrompt_.refreshColours();
        demo_.repaint();
        sheet_.repaint();          // the sheet is drawn from the same skin colours
        ruler_.repaint();
        inspector_.repaint();
        repaint();
    }

    inline void PianoRollPage::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

        const auto bar = getLocalBounds()
                             .reduced (osui::metrics::kPageEdgeX, osui::metrics::kPageEdgeY)
                             .removeFromTop (kBarH);

        // neu::inset already fills with `kWidgetBg` when the neu style is off, so
        // there is no second branch here - one call is the whole of it.
        neu::inset (g, bar.toFloat(), 4.0f, kWidgetBg, 0.55f);
    }

    inline void PianoRollPage::resized()
    {
        auto r = getLocalBounds().reduced (osui::metrics::kPageEdgeX, osui::metrics::kPageEdgeY);

        auto bar = r.removeFromTop (kBarH);
        r.removeFromTop (osui::metrics::kGapRow);
        ruler_.setBounds (r.removeFromTop (kRulerH));
        r.removeFromTop (2);

        // The row bar takes the rightmost sliver of the grid area. It is the
        // scrollbar *and* the row-height handle, so there is nothing beside it.
        rowBar_.setBounds (r.removeFromRight (kBarW));
        const int oldHeight = viewport_.getHeight();
        if (grid_->editingPattern() || (oldHeight > 0 && viewport_.getViewPositionY() != framedY_))
            framedY_ = -1;
        viewport_.setBounds (r);
        applyCellWidth();
        if (framedY_ >= 0 && oldHeight != viewport_.getHeight()) frameProjectRows();

        // The step-width bar and the both-axes corner are overlays: they sit
        // between the toolbar and the ruler, which is where FL puts its own bar,
        // and they cost the page no height at all. Added last, so they draw on top
        // of what they cross.
        {
            const int gy = ruler_.getY() - kTopGripH / 2;
            auto band = juce::Rectangle<int> (viewport_.getX(), gy,
                                              viewport_.getWidth() + kBarW, kTopGripH);
            cornerGrip_.setBounds (band.removeFromRight (kCornerW));
            topBar_.setBounds (band);
        }

        rowBar_.refresh();
        topBar_.refresh();

        auto b = bar.reduced (6, 6);
        demo_.setBounds (getLocalBounds().reduced (osui::metrics::kPageEdgeX, osui::metrics::kPageEdgeY));
        if (demo_.available())
        {
            demoTab_.setBounds (b.removeFromLeft (72));
            b.removeFromLeft (3);
            projectTab_.setBounds (b.removeFromLeft (84));
            b.removeFromLeft (12);
        }

        // Keep PLAY beside PROJECT. At narrow widths collapse menu labels
        // before losing the source readout, export actions or transport.
        projectPlay_.setBounds (b.removeFromLeft (72));
        b.removeFromLeft (osui::metrics::kGapGroup);
        const int room = b.getWidth();
        const bool compact = room < 860;
        gridBtn_.setBounds  (b.removeFromLeft (room < 590 ? 34 : compact ? 108 : 134));
        b.removeFromLeft (osui::metrics::kGapHair);
        snapBtn_.setBounds  (b.removeFromLeft (room < 635 ? 34 : compact ? 72 : 80));
        b.removeFromLeft (osui::metrics::kGapHair);
        stampBtn_.setBounds (b.removeFromLeft (room < 690 ? 34 : compact ? 86 : 108));
        b.removeFromLeft (osui::metrics::kGapHair);
        scaleBtn_.setBounds (b.removeFromLeft (room < 755 ? 34 : compact ? 86 : 108));
        b.removeFromLeft (osui::metrics::kGapGroup);

        // The two icon-only buttons are square-ish: a glyph alone does not need
        // a label's width, and giving it one only makes the row longer.
        set_.setBounds   (b.removeFromLeft (34));
        b.removeFromLeft (osui::metrics::kGapHair);
        moreBtn_.setBounds (b.removeFromLeft (34));
        b.removeFromLeft (osui::metrics::kGapGroup);

        // The export chip is pinned right, and the readout takes what is left -
        // the chip is the one thing that must not be squeezed below its label.
        chip_.setBounds (b.removeFromRight (kChipW).reduced (0, 2));
        b.removeFromRight (osui::metrics::kGapGroup);
        saveProject_.setBounds (b.removeFromRight (142));
        b.removeFromRight (osui::metrics::kGapGroup);
        savePrompt_.setBounds (getLocalBounds());
        copyPrompt_.setBounds (getLocalBounds());
        readout_.setBounds (b.removeFromTop (b.getHeight() / 2));
        hint_.setBounds (b);

        // The sheet hangs under the SET button, clamped so it is never half off
        // the page; the dismiss layer is the whole page.
        dismisser_.setBounds (getLocalBounds());
        const int sh = SettingsSheet::totalHeight();
        const int sx = juce::jlimit (0, juce::jmax (0, getWidth() - SettingsSheet::kW),
                                     set_.getX() - SettingsSheet::kW + set_.getWidth());
        const int sy = juce::jlimit (0, juce::jmax (0, getHeight() - sh),
                                     set_.getBottom() + 2);
        sheet_.setBounds (sx, sy, SettingsSheet::kW, sh);
    }

    // Check at input time as well as on the timer. A replacement can arrive
    // while this page is hidden or between the press and release of a note.
    inline bool PianoRollPage::syncHistory()
    {
        const auto revision = proc_.patternHistoryRevision();
        if (publishing_ || (revision == historyRev_
            && (! pendingDrag_ || lastRev_ == proc_.notePatternRevision()))) return false;
        historyRev_ = revision;
        pendingDrag_ = false;
        // Local edits already own their revision. A different history means
        // a new PROJECT, even when the replacement has the same tick count.
        timeline_.fit();
        applyCellWidth();
        frameProjectRows();
        closeInspector();
        closeDropMenu();
        grid_->retireGesture();
        undoStack_.assign (1, proc_.notePattern());
        redoStack_.clear();
        return true;
    }

    inline void PianoRollPage::recordCurrentPattern()
    {
        // The undo record happens after the edit, which is what makes it the
        // record of "where the edit ended" - the bottom of the stack is the
        // state the page opened with, and undo walks back down that trail.
        // Serialised comparison rather than operator==, so an edit that puts
        // the pattern back where it was leaves no entry to undo through.
        const juce::String snap = proc_.notePattern().toString();
        if (undoStack_.empty() || undoStack_.back().toString() != snap)
        {
            undoStack_.push_back (proc_.notePattern());
            if ((int) undoStack_.size() > 64)
                undoStack_.erase (undoStack_.begin());
            redoStack_.clear();
        }
    }

    inline void PianoRollPage::pushEdit (bool recordUndo, bool restoring)
    {
        framedY_ = -1;
        if (recordUndo) recordCurrentPattern();

        pendingDrag_ = ! recordUndo && ! restoring && lastRev_ == proc_.notePatternRevision();
        {
            // A host can call back into the editor during notification. Keep
            // only the revision this edit actually owns, then check again.
            const juce::ScopedValueSetter<bool> guard (publishing_, true);
            historyRev_ = proc_.notePatternChanged (recordUndo || restoring);
        }
        lastRev_ = proc_.notePatternRevision();
        syncHistory();
        applyCellWidth();             // a shorter pattern means wider steps
        updateButtons();
        updateReadout();
    }

    // The undo entry for a drag. The frames of the drag all called
    // pushEdit(false) - every one of them is a different pattern, and recording
    // them all is what made a single Ctrl+Z after a drag walk back one frame at a
    // time. So the gesture files its own entry here: the pattern it started from,
    // then the pattern it settled on (pushEdit(true) below adds the second half).
    // A drag that ends where it began adds nothing, which is what keeps a plain
    // click on a note - select it, no movement - from leaving an undo step that
    // undoes nothing.
    inline void PianoRollPage::pushEditGesture (const errasynth::NotePattern& before)
    {
        // toString() is a std::string, and comparing it against a juce::String
        // picks no overload - so keep both sides the type they come in as.
        const auto was = before.toString();
        if (was != proc_.notePattern().toString()
            && (undoStack_.empty() || undoStack_.back().toString() != was))
        {
            undoStack_.push_back (before);
            if ((int) undoStack_.size() > 64)
                undoStack_.erase (undoStack_.begin());
        }

        pushEdit (true);
    }

    inline void PianoRollPage::undoPattern()
    {
        syncHistory();
        if (grid_->editingPattern())
        {
            // Before mouseUp the visible edit is only a preview. Put it on
            // the local stack for Redo without committing it to the host.
            grid_->retireGesture();
            pendingDrag_ = false;
            recordCurrentPattern();
        }
        if (undoStack_.size() < 2)
        {
            hint_.setText ("nothing to undo", juce::dontSendNotification);
            return;
        }
        redoStack_.push_back (undoStack_.back());
        undoStack_.pop_back();
        proc_.notePattern() = undoStack_.back();
        proc_.notePattern().normalise();
        pushEdit (false, true);
    }

    inline void PianoRollPage::redoPattern()
    {
        syncHistory();
        if (redoStack_.empty())
        {
            hint_.setText ("nothing to redo", juce::dontSendNotification);
            return;
        }
        // A late drag frame must never overwrite the restored notes.
        if (grid_->editingPattern()) grid_->retireGesture();
        undoStack_.push_back (redoStack_.back());
        redoStack_.pop_back();
        proc_.notePattern() = undoStack_.back();
        proc_.notePattern().normalise();
        pushEdit (false, true);
    }

    // Frame the complete PROJECT on first layout or replacement, never on a
    // local edit or horizontal zoom. A temporary overview leaves the saved
    // row height alone. The empty project starts at middle C.
    inline void PianoRollPage::frameProjectRows()
    {
        const int height = viewport_.getMaximumVisibleHeight();
        if (height <= 0) { framedY_ = 0; return; }
        const auto& p = proc_.notePattern();
        int low = 60, high = 60;
        if (p.count > 0) low = high = p.notes[0].pitch;
        for (int i = 1; i < p.count; ++i)
        {
            low = juce::jmin (low, p.notes[i].pitch);
            high = juce::jmax (high, p.notes[i].pitch);
        }
        const int preferred = manualRowH_ > 0 ? juce::jlimit (kMinRowH, kMaxRowH, manualRowH_) : kRowH;
        const int row = juce::jlimit (1, preferred, height / (high - low + 1));
        grid_->setRowHeight (row);
        const int y = ((2 * kHighestPitch - low - high + 1) * row - height) / 2;
        viewport_.setViewPosition (viewport_.getViewPositionX(), juce::jmax (0, y));
        framedY_ = viewport_.getViewPositionY();
    }

    // The hidden native scrollbars take no space. Keep the key gutter outside
    // the musical span, and use the full viewport even before the grid grows.
    inline void PianoRollPage::applyCellWidth()
    {
        timeline_.layout (viewport_.getMaximumVisibleWidth(), proc_.notePattern().clampedLength());
        grid_->refresh();
        rulerScrolled();
    }

    inline void PianoRollPage::Grip::paint (juce::Graphics& g)
    {
        const auto r = getLocalBounds();

        if (hover_)
            g.fillAll (kAccentOsc.base.withAlpha (0.10f));

        g.setColour (kBody.withAlpha (0.22f));
        g.fillRect (0, 0, r.getWidth(), 1);

        g.setColour (hover_ ? kAccentOsc.base.withAlpha (0.90f)
                            : kOffText.withAlpha (0.45f));
        g.fillRoundedRectangle (juce::Rectangle<int> (8, 20).withCentre (r.getCentre()).toFloat(), 4.0f);
    }

    inline void PianoRollPage::rulerScrolled()
    {
        refreshRuler();
        rowBar_.refresh();      // the thumb follows the view
        topBar_.refresh();
    }

    // One call that keeps the ruler and the grid one number apart. Every path
    // that changes anything the ruler draws ends here, which is why the bar
    // numbers cannot slide out from under the notes they label.
    inline void PianoRollPage::refreshRuler()
    {
        ruler_.setMetrics (timeline_, viewport_.getViewPositionX());
    }

    // One notch of Ctrl+wheel, anchored on the pointer: the tick under the hand
    // before the zoom is the tick under it after, which is what stops the grid
    // from sliding away under the note being reached for.
    inline void PianoRollPage::zoomCellWidth (int direction, int anchorX)
    {
        const auto view = viewport_.getViewPosition(); // before JUCE clamps a shrinking grid
        const int x = timeline_.zoomAt (direction, anchorX, view.x);
        applyCellWidth();
        viewport_.setViewPosition (x, view.y);
    }

    inline void PianoRollPage::setRowHeightAnchored (int h, int anchorY)
    {
        const int pitch = kHighestPitch - anchorY / juce::jmax (1, grid_->rowHeight());

        framedY_ = -1;
        manualRowH_ = juce::jlimit (kMinRowH, kMaxRowH, h);
        grid_->setRowHeight (manualRowH_);
        refreshRuler();

        const int newY = (kHighestPitch - pitch) * manualRowH_;
        const juce::Point<int> view = viewport_.getViewPosition();
        viewport_.setViewPosition (view.x, juce::jmax (0, view.y + (newY - anchorY)));
    }

    inline void PianoRollPage::dragRowHeight (int h)
    {
        // Anchored on the top visible row: the row the eye is reading stays put
        // while everything under it stretches. Anchoring anywhere else makes the
        // content slide away from the pointer mid-drag, which is the whole
        // difference between a zoom that feels solid and one that fights back.
        setRowHeightAnchored (h, viewport_.getViewPosition().y);
    }

    inline void PianoRollPage::commitRowHeight()
    {
        // Written once, on the way out of the gesture: save() touches a file, and
        // a drag reports every frame.
        UiSettings::get().setRollRowHeight (manualRowH_);
    }

    // The note inspector. Anchored on the note, clamped to the page, and pushed
    // to the note's right so it does not sit on the thing it describes.
    inline void PianoRollPage::openInspectorFor (const errasynth::NoteId& id)
    {
        auto& pat = proc_.notePattern();
        const int at = pat.indexOf (id);
        if (at < 0)
            return;
        inspectorId_ = id;

        inspector_.setTarget (inspector_.read());
        inspector_.setVisible (true);
        inspector_.toFront (false);

        const juce::Rectangle<int> nr = grid_->rectOf (pat.notes[at]);
        const juce::Point<int> view = viewport_.getViewPosition();
        juce::Point<int> p = viewport_.getPosition() + nr.getTopLeft() - view;
        p.x += nr.getWidth() + 6;

        p.x = juce::jlimit (0, juce::jmax (0, getWidth()  - roll::NoteInspector::kW), p.x);
        p.y = juce::jlimit (0, juce::jmax (0, getHeight() - roll::NoteInspector::kH), p.y);
        inspector_.setBounds (p.x, p.y, roll::NoteInspector::kW, roll::NoteInspector::kH);
        inspector_.repaint();
    }

    inline void PianoRollPage::closeInspector()
    {
        if (inspector_.isVisible())
            inspector_.setVisible (false);
    }

    // Re-reads the note the box is on. A note that is gone closes the box
    // rather than showing "no note": an editor that keeps a panel open on
    // nothing is an editor that has lost track.
    inline void PianoRollPage::syncInspector()
    {
        if (! inspector_.isVisible())
            return;
        const auto t = inspector_.read();
        if (! t.valid)
        {
            closeInspector();
            return;
        }
        inspector_.setTarget (t);
    }

    // The scale row's one action. It guesses, says what it guessed in the hint
    // line, and turns the scale on - which is the whole of what "detect" should
    // do: a guess the user has to go and find is a guess they will not trust.
    inline void PianoRollPage::detectScaleFromPattern()
    {
        const auto g = roll::detectScale (proc_.notePattern());
        if (! g.found)
        {
            hint_.setText ("too few notes to guess a key", juce::dontSendNotification);
            return;
        }

        auto& s = UiSettings::get();
        s.setRollScaleRoot (g.root);
        s.setRollScaleType (g.type);

        hint_.setText ("sounds like " + scaleRootName (g.root) + " "
                                       + scaleTypeName (g.type),
                       juce::dontSendNotification);
        updateReadout();
        repaint();
    }

    inline void PianoRollPage::followPlayhead (int x)
    {
        // Keep the head inside the middle of the view rather than paging at the
        // rim: a view that only moves when the head touches the edge reads as a
        // stutter, and the point of following is to stop having to look for it.
        if (! flag (UiSettings::rollFollowBit))
            return;

        const int viewW = viewport_.getMaximumVisibleWidth();
        if (viewW <= 0)
            return;

        // Viewport has no setViewPositionX - only the pair - so the vertical
        // position is carried through rather than reset.
        const int left = viewport_.getViewPositionX();
        const int y    = viewport_.getViewPositionY();
        if (x >= left + (viewW * 3) / 4)
            viewport_.setViewPosition (juce::jmax (0, x - viewW / 4), y);
        else if (x < left)
            viewport_.setViewPosition (juce::jmax (0, x - viewW / 2), y);
    }

    inline bool PianoRollPage::setPatternLength (int steps, bool resetSwing)
    {
        syncHistory();
        const int length = juce::jlimit (1, errasynth::NotePattern::kMaxTicks,
                                        steps * errasynth::NotePattern::kTicksPerStep);
        auto& pat = proc_.notePattern();
        if (! pat.wheel.fits (length * pat.wheelScale))
        {
            closeDropMenu();
            dismisser_.setVisible (false);
            updateButtons();
            hint_.setText ("Keep a longer loop or clear CC1 first", juce::dontSendNotification);
            return false;
        }
        // normalise() would erase an onset outside the shorter loop.
        // Retain cross-boundary sustains in PROJECT, but never lose an attack.
        if (length < pat.clampedLength())
            for (int i = 0; i < pat.count; ++i)
            {
                const auto& note = pat.notes[i];
                if ((resetSwing ? note.start : pat.noteStartTicks (note)) < length) continue;
                closeDropMenu();
                dismisser_.setVisible (false);
                updateButtons();
                hint_.setText ("Move notes inside the shorter loop first", juce::dontSendNotification);
                return false;
            }
        if (resetSwing) pat.swing = 0.f;
        pat.length = length;
        pat.normalise();
        pushEdit();
        return true;
    }

    inline void PianoRollPage::setSwing (float amount)
    {
        syncHistory();
        proc_.notePattern().swing = juce::jlimit (0.0f, 1.0f, amount);
        pushEdit();
    }

    inline void PianoRollPage::clearPattern()
    {
        syncHistory();
        // Silence first, then forget: a note already sounding would otherwise
        // ring out its own length after the grid had been emptied, which reads
        // as "clear did nothing".
        proc_.noteSequencer().requestAllNotesOff();
        proc_.notePattern().clear();
        pushEdit();
    }

    inline void PianoRollPage::setProjectRunning (bool play)
    {
        if (! play)
            proc_.stopProjectPreview();
        else if (! proc_.projectPreviewActive() && ! proc_.projectHostBusy() && proc_.notePattern().count > 0)
        {
            // Cancel the shared DEMO request, including any pending retry.
            // Only an explicit click can start PROJECT. Polling never does.
            demo_.stopPreview();
            hint_.setText ({}, juce::dontSendNotification);
            if (! proc_.startProjectPreview())
            {
                const char* reason = proc_.projectHostBusy() ? "Stop host to play"
                                    : ! proc_.audioPrepared() || proc_.isSuspended() || proc_.isNonRealtime()
                                        ? "Check live audio" : "Retry after notes fade";
                hint_.setText (reason, juce::dontSendNotification);
            }
        }
        updateProjectPlay();
    }

    inline void PianoRollPage::updateProjectPlay()
    {
        const bool local = proc_.projectPreviewActive();
        const bool hostPlaying = proc_.projectHostBusy();
        const bool empty = proc_.notePattern().count == 0;
        projectPlay_.setEnabled (local || (! hostPlaying && ! empty));
        if (projectPlay_.getToggleState() != local)
        {
            projectPlay_.setToggleState (local, juce::dontSendNotification);
            projectPlay_.setName (local ? "Stop PROJECT" : "Play PROJECT");
            // JUCE exposes the button text to assistive clients, independently of its name.
            projectPlay_.setButtonText (projectPlay_.getName());
            if (auto* handler = projectPlay_.getAccessibilityHandler())
                handler->notifyAccessibilityEvent (juce::AccessibilityEvent::titleChanged);
            projectPlay_.setTooltip (local ? "Stop PROJECT (Esc)"
                                          : "Play PROJECT while the host is stopped. Starting the host ends the preview.");
            baseReadout_ = projectSource();
            readout_.setText (baseReadout_, juce::dontSendNotification);
            lastPlayX_ = -1;
            grid_->repaint();
        }
        // Leave feedback from edits, imports and exports alone.
        const juce::String text = local ? "Playing PROJECT" : hostPlaying ? "Stop host to play"
                                  : empty ? "Add notes first" : proc_.hostClockAvailable() ? "PLAY to preview" : "";
        if (hint_.getText().isEmpty() || hint_.getText() == playHint_)
            hint_.setText (text, juce::dontSendNotification);
        playHint_ = text;
    }

    inline void PianoRollPage::updateButtons()
    {
        const auto& pat = proc_.notePattern();
        updateProjectPlay();

        dress (set_, settingsOpen());

        // Every trigger states its own name and its current value, and lights up
        // while its list is open - the same convention SET uses, so all of them
        // read alike. The values are the short forms: the full ones live in the
        // lists, which have the room for them.
        const auto& s = UiSettings::get();

        const int lenSteps = pat.clampedLength() / errasynth::NotePattern::kTicksPerStep;
        gridBtn_.setButtonText ("GRID " + lenLabel (lenSteps)
                                         + " - "
                                         + juce::String (juce::roundToInt (pat.clampedSwing() * 100.0f))
                                         + "%");

        snapBtn_.setButtonText  ("SNAP "  + snapShort (s.rollSnap()));
        // "single", not "note": the button's own word is STAMP, so the value is
        // what it stamps - and "note" read as "no chord", which is the absence
        // of a setting rather than the setting it is.
        stampBtn_.setButtonText ("STAMP " + (s.rollChord() > 0
                                                 ? chordShort (s.rollChord())
                                                 : juce::String ("single")));
        scaleBtn_.setButtonText ("SCALE " + scaleShort (s.rollScaleType()));

        dress (gridBtn_,  dropMenuOpen() && dropOwner_ == 3);
        dress (snapBtn_,  dropMenuOpen() && dropOwner_ == 0);
        dress (stampBtn_, dropMenuOpen() && dropOwner_ == 1);
        dress (scaleBtn_, dropMenuOpen() && dropOwner_ == 2);
        dress (moreBtn_,  dropMenuOpen() && dropOwner_ == 4);
    }

    inline void PianoRollPage::locateTo (int tick)
    {
        // With a host, the transport is the host's: FL's playhead is moved by
        // FL, and a plugin that moved its own would sit one block out of step
        // with the sound the host is asking for. So this is deliberately a
        // no-op there rather than a line that quietly does something else.
        if (proc_.hostClockAvailable())
            return;

        const int len = juce::jmax (1, proc_.notePattern().clampedLength());
        const int clamped = juce::jlimit (0, len - 1, tick);

        proc_.setLocatePpq ((double) clamped / (double) errasynth::NotePattern::kPpq);
    }

    inline void PianoRollPage::updateReadout()
    {
        // Both lines of the status area are silent until they have something to
        // say. The summary line went first (every number on it was already
        // beside it); the standing hint goes now, for the same reason in a
        // different dress - "right-drag erases, shift drag clones" is teaching
        // how to edit at the one moment nobody reads, which is while editing.
        //
        // The label itself stays: this is where "nothing to undo", the file an
        // export wrote, and the key a detect guessed come back. What is gone is
        // the permanent sentence underneath them.
        baseReadout_ = projectSource();
        readout_.setText (baseReadout_, juce::dontSendNotification);
        hint_.setText ({}, juce::dontSendNotification);
    }

    // Live info about the note under the drag. Forty times a second is the rate
    // the drag itself runs at, so this appends to the cached summary rather
    // than rebuilding it - and nullptr hands the plain summary back.
    inline void PianoRollPage::dragReadout (const errasynth::Note* n)
    {
        if (n == nullptr)
        {
            readout_.setText (baseReadout_, juce::dontSendNotification);
            return;
        }

        const int beatsPerBar = errasynth::NotePattern::kPpq;
        const int bar = n->start / errasynth::NotePattern::kTicksPerBar + 1;
        const int beat = (n->start % errasynth::NotePattern::kTicksPerBar) / beatsPerBar + 1;
        juce::String extra;
        extra << midiKey::withNumber (n->pitch)
              << "  " << bar << '.' << beat
              << "  len " << juce::String ((double) n->length
                            / (double) errasynth::NotePattern::kTicksPerStep, 2) << " st"
              << "  vel " << juce::String (juce::roundToInt (n->velocity * 127.0f));
        readout_.setText (extra, juce::dontSendNotification);
    }

    // The pointer has reached the rim of the view during a drag: page the view
    // along, so a long pattern is one gesture and not gesture-scroll-gesture.
    // Grid coordinates are the viewport child's coordinates, which is what
    // getViewPosition speaks - no conversion needed.
    inline void PianoRollPage::edgeScrollIfNear (juce::Point<int> p)
    {
        const int vx = viewport_.getViewPositionX();
        const int vy = viewport_.getViewPositionY();
        const int vw = viewport_.getMaximumVisibleWidth();
        const int vh = viewport_.getMaximumVisibleHeight();
        const int margin = 30;

        int nx = vx, ny = vy;
        const int stepX = juce::jlimit (8, 48, int (timeline_.stepWidth() / 2));
        const int stepY = juce::jmax (8, grid_->rowHeight() * 2);

        if (p.x - vx < margin)                nx -= stepX;
        if (vx + vw - p.x < margin)           nx += stepX;
        if (p.y - vy < margin)                ny -= stepY;
        if (vy + vh - p.y < margin)           ny += stepY;

        if (nx != vx || ny != vy)
            viewport_.setViewPosition (nx, ny);
    }

    inline void PianoRollPage::syncFromEngine()
    {
        syncHistory();
        // Let an in-flight project edit deliver mouseUp before changing views.
        if (! isMouseButtonDown (true) && demo_.refresh())
            displayDemo (demo_.available());
        if (demo_.isVisible())
        {
            demo_.poll();
            return;
        }
        if (! isMouseButtonDown (true) && baseReadout_ != projectSource())
        {
            baseReadout_ = projectSource();
            grid_->repaint();
            readout_.setText (baseReadout_, juce::dontSendNotification);
        }
        const auto rev = proc_.notePatternRevision();
        if (rev != lastRev_)
        {
            pendingDrag_ = false;
            lastRev_ = rev;
            applyCellWidth();      // the port or a project load may have changed the length
            updateButtons();
            updateReadout();
            syncInspector();       // the note it is on may have moved or gone
        }

        // Only show a moving head and sounding notes when the project plays.
        updateProjectPlay();
        if (projectRolling())
        {
            const int x = grid_->playheadX();
            if (x != lastPlayX_)
            {
                lastPlayX_ = x;

                // A whole-grid repaint rather than the playhead's own column: the
                // note the head is inside is outlined while it sounds, so what
                // changes is that note and not the three pixels under the head.
                // The Viewport clips the damage to what is on screen, so the cost
                // is the page rather than the grid's 1792px of pitch.
                grid_->repaint();
                followPlayhead (x);
            }
        }
        else if (! proc_.hostClockAvailable() || lastPlayX_ >= 0)
        {
            // Standalone keeps a dim locate line. A stopped host gets no
            // playhead, even if it is still reporting a moving PPQ.
            const int x = proc_.hostClockAvailable() ? -1 : grid_->playheadX();
            if (x != lastPlayX_)
            {
                lastPlayX_ = x;
                grid_->repaint();
            }
        }
    }

    inline bool PianoRollPage::flag (UiSettings::RollFlag f)
    {
        return UiSettings::get().rollFlag (f);
    }

    inline float PianoRollPage::contrastGain()
    {
        // Three steps, applied as one multiplier on every grid alpha. The low
        // step is for a screen where the grid reads as noise and the high one
        // for a dim panel; 1.0 leaves the constants below exactly as they were.
        switch (UiSettings::get().rollContrast())
        {
            case 0:  return 0.55f;
            case 2:  return 1.6f;
            default: return 1.0f;
        }
    }

    inline juce::String PianoRollPage::contrastName (int v)
    {
        return v == 0 ? "low" : (v == 2 ? "high" : "medium");
    }

    inline juce::String PianoRollPage::keyLabelName (int v)
    {
        switch (v)
        {
            case 0:  return "none";
            case 2:  return "all";
            case 3:  return "white";
            default: return "roots";
        }
    }

    inline juce::String PianoRollPage::noteName (int pitch)
    {
        return roll::noteNameOf (pitch);
    }

    // The names the settings sheet shows. Each is a straight lookup so the sheet
    // and the code that acts on the value cannot disagree about what an index
    // means - one table per setting, written once, read by both.
    inline juce::String PianoRollPage::snapName (int v)
    {
        switch (v)
        {
            case 1:  return "1/2 step";
            case 2:  return "1/3 step";
            case 3:  return "1/4 step";
            case 4:  return "1/6 step";
            case 5:  return "off";
            default: return "1 step";
        }
    }

    inline juce::String PianoRollPage::scaleRootName (int v)
    {
        return roll::kPitchNames[juce::jlimit (0, 11, v)];
    }

    inline juce::String PianoRollPage::scaleTypeName (int v)
    {
        return v <= 0 || v >= roll::kScaleCount ? juce::String ("off")
                                                : juce::String (roll::kScaleTypes[v].name);
    }

    inline juce::String PianoRollPage::chordName (int v)
    {
        return v <= 0 || v >= roll::kChordCount ? juce::String ("off")
                                                : juce::String (roll::kChordTypes[v].name);
    }

    inline juce::String PianoRollPage::snapShort (int v)
    {
        // The unit is the button's job to imply: it reads "SNAP 1/4", and the
        // menu it opens spells the same choice "1/4 step".
        static const char* const kShort[] = { "1", "1/2", "1/3", "1/4", "1/6", "off" };
        return kShort[juce::jlimit (0, 5, v)];
    }

    inline juce::String PianoRollPage::scaleShort (int v)
    {
        return v <= 0 || v >= roll::kScaleCount ? juce::String ("off")
                                                : juce::String (roll::kScaleSymbols[v]);
    }

    inline juce::String PianoRollPage::chordShort (int v)
    {
        return v <= 0 || v >= roll::kChordCount ? juce::String ("-")
                                                : juce::String (roll::kChordSymbols[v]);
    }

    inline void PianoRollPage::showSettings (bool on)
    {
        if (on)
            closeDropMenu();            // one floating panel at a time
        dismisser_.setVisible (on);
        sheet_.setVisible (on);
        if (on)
        {
            sheet_.toFront (false);      // above the dismiss layer it is added over
            sheet_.repaint();
        }
        updateButtons();
    }

    inline void PianoRollPage::dress (juce::TextButton& b, bool on)
    {
        b.setClickingTogglesState (false);
        b.setWantsKeyboardFocus (false);
        //  The same pair RecordingPage::dress had, and the same failure: raw
        //  setColour leaves no record, so the row keeps the skin it was dressed
        //  under. Fixed here before it was measured on ROLL because the code is
        //  the same code - see RecordingPage.h for the numbers from REC.
        ostheme::skinColour (b, juce::TextButton::buttonColourId,
                             on ? kHeadingBg : kWidgetBg, on ? -1.0f : 0.9f);
        ostheme::skinColour (b, juce::TextButton::textColourOffId,
                             on ? kHeadingText : kOffText);
    }

    // ---- the toolbar dropdown ------------------------------------------------
    //  Five lists, one component: snap levels, chord families, the scale, the
    //  grid's length and swing, and the pattern-wide actions. The ids are local
    //  to each menu - the same integer can mean a snap level in one and a chord
    //  in another, because the `which` that built the list picks the meaning.
    inline void PianoRollPage::openDropMenu (int which, bool force)
    {
        syncHistory();
        // The same button toggles its own menu closed; a different one swaps.
        // `force` skips that, which a row that has to stay open needs.
        if (! force && dropMenuOpen() && dropOwner_ == which)
        {
            closeDropMenu();
            dismisser_.setVisible (false);
            updateButtons();
            return;
        }

        // Opening the stamp list any other way starts at its top level: the
        // families are what the button is for, and coming back to wherever the
        // last visit ended would be a menu that opens in a different place each
        // time.
        if (which != 1)
            stampFamily_ = -1;

        showSettings (false);            // one floating panel at a time
        auto& s = UiSettings::get();
        auto& pat = proc_.notePattern();

        std::vector<DropMenu::Item> items;
        int columns = 1;
        int rowsHint = 0;

        if (which == 0)                                                  // snap
        {
            items.push_back ({ -1, "main", false, true });
            for (int i = 0; i < 5; ++i)
                items.push_back ({ i, snapName (i), i == s.rollSnap() });
            items.push_back ({ -1, "free", false, true });
            items.push_back ({ 5, snapName (5), s.rollSnap() == 5 });
        }
        else if (which == 1)                                             // stamp
        {
            if (stampFamily_ < 0)
            {
                items.push_back ({ 0, "single note", s.rollChord() == 0 });
                items.push_back ({ -1, "chords", false, true });
                for (int f = 0; f < roll::kChordFamilyCount; ++f)
                    items.push_back ({ kStampFamilyBase + f, roll::kChordFamilyNames[f],
                                       false, false, false, true });
            }
            else
            {
                // The family's own chords, with the way back at the top - the
                // "drill in, step back" shape rather than a fly-out submenu,
                // because a fly-out inside a self-drawn panel is a second
                // window to position and a hover delay to tune.
                items.push_back ({ kStampBack, "< back" });
                for (int i = 1; i < roll::kChordCount; ++i)
                    if (roll::kChordFamilyOf[i] == stampFamily_)
                        items.push_back ({ i, chordName (i), i == s.rollChord() });
            }
        }
        else if (which == 2)                                             // scale
        {
            // No root: the root is what "detect from the pattern" works out,
            // and picking one by hand was a twelve-row list nobody used.
            items.push_back ({ 100, "snap to the scale",
                               s.rollFlag (UiSettings::rollScaleSnapBit), false, true });
            items.push_back ({ 101, "detect from the pattern" });
            items.push_back ({ -1, "type", false, true });
            for (int i = 0; i < roll::kScaleCount; ++i)
                items.push_back ({ 300 + i, scaleTypeName (i), i == s.rollScaleType() });
            columns = 2;
        }
        else if (which == 3)                                             // grid
        {
            const int lenSteps = pat.clampedLength() / errasynth::NotePattern::kTicksPerStep;
            items.push_back ({ -1, "length", false, true });
            for (int i = 0; i < kGridLenCount; ++i)
                items.push_back ({ kGridLenBase + i,
                                   lenLabel (kGridLens[i]),
                                   lenSteps == kGridLens[i] });
            items.push_back ({ -1, "swing", false, true });
            for (int i = 0; i < kGridSwingCount; ++i)
                items.push_back ({ kGridSwingBase + i,
                                   juce::String (juce::roundToInt (kGridSwings[i] * 100.0f)) + "%",
                                   std::abs (pat.clampedSwing() - kGridSwings[i]) < 0.01f });
            // Two columns: length (1 heading + 8 choices) on the left, swing
            // (1 heading + 4 choices) beside it. One column of 14 rows is
            // taller than the page (311 px), and openList fills column-major,
            // so 9 rows puts the length list in the first column and swing at
            // the top of the second.
            columns  = 2;
            rowsHint = 1 + kGridLenCount;
        }
        else                                                             // more
        {
            if (proc_.notePattern().wheel.count)
                items.push_back ({ kMoreClearWheel, "clear CC1 only" });
            items.push_back ({ kMoreClear, "clear the pattern" });
            items.push_back ({ kMoreReset, "reset length and swing" });

            // Keep the existing standalone shortcut in MORE.
            if (! proc_.hostClockAvailable())
                items.push_back ({ kMoreClock,
                                   juce::String (proc_.projectPreviewActive() ? "stop" : "start")
                                       + " the internal clock" });
        }

        dropOwner_ = which;
        dismisser_.setVisible (true);
        drop_.openList (std::move (items), columns, rowsHint);

        // Hung under its own button, clamped to the page the way the sheet is.
        juce::TextButton& btn = which == 0 ? snapBtn_
                              : which == 1 ? stampBtn_
                              : which == 2 ? scaleBtn_
                              : which == 3 ? gridBtn_ : moreBtn_;
        const int sx = juce::jlimit (0, juce::jmax (0, getWidth() - drop_.getWidth()),
                                     btn.getX() + btn.getWidth() - drop_.getWidth());
        const int sy = juce::jlimit (0, juce::jmax (0, getHeight() - drop_.getHeight()),
                                     btn.getBottom() + 2);
        drop_.setTopLeftPosition (sx, sy);

        drop_.onPick = [this, which, revision = historyRev_] (int id)
        {
            if ((which == 3 || which == 4) && revision != proc_.patternHistoryRevision())
            {
                syncHistory();
                return;
            }
            auto& st = UiSettings::get();

            // A row that must not close the list: a switch it flipped, an
            // action that changes what the rest of the list shows, or a level
            // it stepped into. Everything else is "chosen, moving on".
            bool keepOpen = false;

            if (which == 0 && id >= 0 && id < 6)
                st.setRollSnap (id);
            else if (which == 1 && id >= 0 && id < roll::kChordCount)
            {
                st.setRollChord (id);
                stampFamily_ = -1;
            }
            else if (which == 1 && id >= kStampFamilyBase
                                && id < kStampFamilyBase + roll::kChordFamilyCount)
            {
                stampFamily_ = id - kStampFamilyBase;
                keepOpen = true;
            }
            else if (which == 1 && id == kStampBack)
            {
                stampFamily_ = -1;
                keepOpen = true;
            }
            else if (which == 2 && id == 100)
            {
                st.setRollFlag (UiSettings::rollScaleSnapBit,
                               ! st.rollFlag (UiSettings::rollScaleSnapBit));
                keepOpen = true;
            }
            else if (which == 2 && id == 101)
            {
                detectScaleFromPattern();
                keepOpen = true;
            }
            else if (which == 2 && id >= 300 && id < 300 + roll::kScaleCount)
                st.setRollScaleType (id - 300);
            else if (which == 3 && id >= kGridLenBase && id < kGridLenBase + kGridLenCount)
            {
                if (! setPatternLength (kGridLens[id - kGridLenBase])) return;
            }
            else if (which == 3 && id >= kGridSwingBase && id < kGridSwingBase + kGridSwingCount)
                setSwing (kGridSwings[id - kGridSwingBase]);
            else if (which == 4 && id == kMoreClear)
                clearPattern();
            else if (which == 4 && id == kMoreReset)
            {
                if (! setPatternLength (errasynth::NotePattern::kDefaultSteps, true)) return;
            }
            else if (which == 4 && id == kMoreClearWheel)
            {
                proc_.notePattern().wheel.count = 0;
                pushEdit();
            }
            else if (which == 4 && id == kMoreClock && ! proc_.hostClockAvailable())
                setProjectRunning (! proc_.projectPreviewActive());
            else
                return;               // a heading, or an id this menu never made

            updateButtons();          // the buttons carry the values now
            updateReadout();
            grid_->repaint();

            if (keepOpen)
            {
                openDropMenu (which, true);   // re-list in place, still open
                return;
            }

            closeDropMenu();
            dismisser_.setVisible (false);
            updateButtons();
        };
        updateButtons();
    }

    inline void PianoRollPage::DropMenu::openList (std::vector<Item> items, int columns, int rowsHint)
    {
        items_ = std::move (items);
        columns_ = juce::jmax (1, columns);
        rows_ = rowsHint > 0 ? rowsHint
                             : (int) ((items_.size() + (size_t) columns_ - 1) / (size_t) columns_);
        rows_ = juce::jmax (1, rows_);
        // How many columns the items actually need at this row count.
        columns_ = juce::jmax (columns_,
                               (int) ((items_.size() + (size_t) rows_ - 1) / (size_t) rows_));
        setSize (kPad * 2 + columns_ * kColW, kPad * 2 + rows_ * kRowH);
        hover_ = -1;
        setVisible (true);
        toFront (false);              // above the dismiss layer it is added over
        repaint();
    }

    inline juce::Rectangle<int> PianoRollPage::DropMenu::itemRect (int i) const
    {
        const int c = i / juce::jmax (1, rows_);
        const int r = i % juce::jmax (1, rows_);
        return { kPad + c * kColW, kPad + r * kRowH, kColW - 4, kRowH };
    }

    inline int PianoRollPage::DropMenu::itemAt (juce::Point<int> p) const
    {
        for (int i = 0; i < (int) items_.size(); ++i)
            if (itemRect (i).contains (p))
                return i;
        return -1;
    }

    inline void PianoRollPage::DropMenu::paint (juce::Graphics& g)
    {
        // The sheet's panel, not a system menu: this is part of the page.
        neu::inset (g, getLocalBounds().toFloat().reduced (0.5f), 5.0f, kWidgetBg, 0.9f);
        g.setColour (kBody.withAlpha (0.35f));
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 5.0f, 0.5f);

        for (int i = 0; i < (int) items_.size(); ++i)
        {
            const auto& item = items_[(size_t) i];
            auto r = itemRect (i);

            if (item.heading)
            {
                g.setColour (kOffText);
                g.setFont (osui::valueFont (10.0f));
                g.drawText (item.label.toUpperCase(), r.withTrimmedLeft (6),
                            juce::Justification::centredLeft, false);
                g.setColour (kBody.withAlpha (0.22f));
                g.fillRect (r.withY (r.getBottom() - 1).withHeight (1));
                continue;
            }

            if (i == hover_)
            {
                g.setColour (kHeadingBg.withAlpha (0.55f));
                g.fillRoundedRectangle (r.toFloat().reduced (1.0f, 1.0f), 3.0f);
            }

            // The mark: a box for a switch, a dot for one of a set - the two
            // things a list can mean, told apart at a glance instead of by
            // reading. A menu that marks nothing makes the value a thing to
            // remember rather than a thing to see.
            if (item.checked)
            {
                g.setColour (kHeadingText);
                const float cx = (float) (r.getX() + 14);
                const float cy = (float) (r.getCentreY());

                if (item.toggle)
                {
                    g.drawRoundedRectangle (cx - 4.0f, cy - 4.0f, 9.0f, 9.0f, 2.0f, 1.0f);
                    g.drawLine (cx - 2.0f, cy, cx - 0.5f, cy + 2.0f, 1.5f);
                    g.drawLine (cx - 0.5f, cy + 2.0f, cx + 3.0f, cy - 2.5f, 1.5f);
                }
                else
                {
                    g.fillEllipse (cx - 3.0f, cy - 3.0f, 6.0f, 6.0f);
                }
            }

            if (item.submenu)
            {
                g.setColour (kOffText);
                const float cx = (float) (r.getRight() - 12);
                const float cy = (float) r.getCentreY();
                g.drawLine (cx - 1.0f, cy - 3.5f, cx + 2.0f, cy, 1.2f);
                g.drawLine (cx + 2.0f, cy, cx - 1.0f, cy + 3.5f, 1.2f);
            }

            g.setColour (item.checked ? kHeadingText : kOffText);
            g.setFont (osui::valueFont (11.5f));
            g.drawText (item.label, r.withTrimmedLeft (26), juce::Justification::centredLeft, false);
        }
    }

    inline void PianoRollPage::DropMenu::mouseMove (const juce::MouseEvent& e)
    {
        const int i = itemAt (e.getPosition());
        const int next = (i >= 0 && ! items_[(size_t) i].heading) ? i : -1;
        if (next != hover_)
        {
            hover_ = next;
            repaint();
        }
    }

    inline void PianoRollPage::DropMenu::mouseDown (const juce::MouseEvent& e)
    {
        const int i = itemAt (e.getPosition());
        if (i < 0 || items_[(size_t) i].heading)
            return;
        if (onPick)
            onPick (items_[(size_t) i].id);
    }

    // ---- the grid -----------------------------------------------------------

    inline void PianoRollPage::Grid::refresh()
    {
        const int w = owner_.timeline_.fullWidth();
        const int h = (kHighestPitch - kLowestPitch + 1) * rowH_;
        if (getWidth() != w || getHeight() != h)
            setSize (w, h);
        repaint();
    }

    // The playhead, in ticks: one conversion from the host's ppq, then the grid
    // draws it wherever a tick lands. It is a tick rather than a step for the
    // same reason everything else is - a playhead that could only stand on the
    // lines would be a lie at any zoom fine enough to see the difference.
    inline int PianoRollPage::Grid::playheadTick() const
    {
        const auto& pat = proc_.notePattern();
        const double patLen = pat.patternLengthPpq();
        if (patLen <= 0.0)
            return 0;
        double pos = std::fmod (proc_.sequencerPpq(), patLen);
        if (pos < 0.0)
            pos += patLen;
        return errasynth::NotePattern::ppqToTicks (pos);
    }

    inline int PianoRollPage::Grid::playheadX() const
    {
        return xForTick ((double) playheadTick());
    }

    inline void PianoRollPage::Grid::paint (juce::Graphics& g)
    {
        paintGrid (g);
        paintKeys (g);
        paintNotes (g);
        paintMarquee (g);

        // Notes on their way out, above the band: a fade that something else
        // can paint across reads as a rendering fault rather than as a note
        // leaving.
        for (const auto& gh : ghosts_)
        {
            const float k = juce::jlimit (0.0f, 1.0f, 1.0f - gh.age / kGhostLife);
            g.setColour (kAccentOsc.base.withAlpha (0.5f * k));
            g.fillRoundedRectangle (gh.rect.reduced (2.0f * (1.0f - k)), 2.0f);
        }

        // The playhead, over everything. Dim while the transport is not rolling:
        // that is the only answer to "where did that click put it", and it is
        // what the standalone's locate leaves behind.
        //
        // With a host, though, a stopped playhead is not drawn at all: its
        // position is the host's, the host already shows it in its own timeline,
        // and a line here that nobody moved reads as a ghost. (It really was
        // one: the position used to come from the engine's free-running clock,
        // so the line swept across a stopped project.)
        {
            const bool rolling = owner_.projectRolling();
            const bool ourOwnClock = ! proc_.hostClockAvailable();

            if (ourOwnClock || rolling)
            {
                g.setColour (kDanger.withAlpha (rolling ? 0.85f : 0.35f));
                g.fillRect (playheadX(), 0, rolling ? 2 : 1, getHeight());
            }
        }
    }

    inline void PianoRollPage::Grid::paintGrid (juce::Graphics& g)
    {
        const auto& pat = proc_.notePattern();
        const auto& timeline = owner_.timeline_;
        const int gridW = timeline.width();
        const int rowH  = juce::jmax (1, rowH_);
        const float gain = PianoRollPage::contrastGain();

        g.fillAll (kPlotBg);

        // Scale shading goes in first, under everything else: the rows the
        // scale does not claim go dark, so a melody that stays in key reads as
        // a path rather than as a grid. The root's own rows get a wash of the
        // LFO accent, which is how the octave is found without reading a label.
        const int scaleType = UiSettings::get().rollScaleType();
        if (scaleType > 0 && scaleType < roll::kScaleCount)
        {
            const int root = UiSettings::get().rollScaleRoot();
            const bool shades = roll::kScaleTypes[scaleType].mask != 0xFFFu;
            for (int pitch = kLowestPitch; pitch <= kHighestPitch; ++pitch)
            {
                const int y = yForPitch (pitch);
                if (shades && ! roll::pitchInScale (pitch, root, scaleType))
                {
                    // "Not this one" is one step of contrast away from the grid,
                    // not one step darker: on a dark plot a black wash adds
                    // nothing, so the veil flips to a light one and the row still
                    // reads as excluded.
                    g.setColour (ostheme::inkOn (kPlotBg, juce::Colours::black,
                                                 juce::jmin (0.4f, 0.16f * gain)));
                    g.fillRect (kKeysW, y, gridW, rowH);
                }
                else if (pitch % 12 == root)
                {
                    g.setColour (kAccentLfo.base.withAlpha (juce::jmin (0.4f, 0.09f * gain)));
                    g.fillRect (kKeysW, y, gridW, rowH);
                }
            }
        }

        // Black-key rows are shaded, which is the whole of what makes a grid of
        // squares read as a keyboard. Derived from the pitch, not from a table
        // of row indices, so it stays right at every octave.
        //
        // "Invert" moves the shading to the white rows - the same picture read
        // the other way round. FL's Invert grid swaps two bar-line weights; a
        // grid whose only two-tone feature is which rows are dark inverts the
        // thing it has.
        if (PianoRollPage::flag (UiSettings::rollBlackRowsBit))
        {
            static const bool black[12] = { false, true, false, true, false, false, true, false, true, false, true, false };
            const bool inverted = PianoRollPage::flag (UiSettings::rollInvertGridBit);
            for (int pitch = kLowestPitch; pitch <= kHighestPitch; ++pitch)
            {
                if (black[pitch % 12] == inverted)
                    continue;
                g.setColour (ostheme::inkOn (kPlotBg, juce::Colours::black,
                                             juce::jmin (0.4f, 0.10f * gain)));
                g.fillRect (kKeysW, yForPitch (pitch), gridW, rowH);
            }
        }

        // The row the gutter is holding a note on glows faintly for as long as
        // it sounds - the ear's own feedback loop, drawn. It sits above the
        // scale and black-row shading and below the lines, so it cannot be
        // mistaken for either.
        if (auditionPitch_ >= kLowestPitch && auditionPitch_ <= kHighestPitch)
        {
            g.setColour (kAccentOsc.base.withAlpha (0.10f));
            g.fillRect (kKeysW, yForPitch (auditionPitch_), gridW, rowH);
        }

        // Row lines.
        g.setColour (kBody.withAlpha (juce::jmin (0.5f, 0.18f * gain)));
        for (int pitch = kLowestPitch; pitch <= kHighestPitch + 1; ++pitch)
            g.fillRect (kKeysW, yForPitch (pitch), gridW, 1);

        // Column lines: every step faint, every beat (four steps) solid, so the
        // bar structure is visible without counting. Turning the two weights off
        // leaves one weight for everything, which is the "I just want a grid"
        // case rather than a mistake.
        //
        // ★ The weights are derived from the two colours the line is drawn
        //   *between*, not written as alphas. `kBody` over `kPlotBg` is a step of
        //   about 52/255 on the dark skin and about 28/255 on NeuLight, so one
        //   constant pair (0.16 / 0.42) drew a grid of 8/255 and 22/255 on dark
        //   and of 4/255 and 12/255 on light - the same code, a grid on one skin
        //   and a rumour of one on the other. Measured 10-16 in NeuLight: step
        //   lines 4-5/255, beat lines 11-14/255 over a 221/255 field.
        //   Solving for the alpha that lands on a target delta gives both skins
        //   the same grid, and leaves the dark one within a couple of points of
        //   where it was (8/52 = 0.154 against the old 0.16).
        const float bgLum   = juce::Colour (kPlotBg).getPerceivedBrightness();
        const float bodyLum = juce::Colour (kBody).getPerceivedBrightness();
        const float span    = juce::jmax (1.0f, std::abs (bodyLum - bgLum) * 255.0f);
        // Targets chosen so the beat line is the one you read the bar from and
        // the step line is the one you read the position in: 20 clears the
        // 12/255 the light skin was measured short of, and 8 is the least that
        // still reads as a line on a bright field.
        const float stepAlpha = juce::jlimit (0.0f, 1.0f, 8.0f  * gain / span);
        const float beatAlpha = juce::jlimit (0.0f, 1.0f, 20.0f * gain / span);
        const bool twoWeights = PianoRollPage::flag (UiSettings::rollBeatShadingBit);

        // Finer than a step, when the snap is. A note can land between the step
        // lines - that is the whole reason the model counts ticks - but until
        // now nothing on screen said where "between" was, so a 1/4-step snap
        // placed notes at positions the grid could not show. Half the step
        // line's alpha, so the step grid still reads as *the* grid, and skipped
        // once the spacing falls under four pixels, where more lines would be a
        // grey wash rather than a grid.
        const int unit = snapUnit();
        if (unit > 0 && unit < errasynth::NotePattern::kTicksPerStep)
        {
            const double pxPerTick = double (gridW) / timeline.ticks();
            if ((double) unit * pxPerTick >= 4.0)
            {
                g.setColour (kBody.withAlpha (stepAlpha * 0.5f));
                for (int t = unit; t < pat.clampedLength(); t += unit)
                {
                    if ((t % errasynth::NotePattern::kTicksPerStep) == 0)
                        continue;                     // a step line is already there
                    const int x = xForTick (t);
                    g.fillRect (x, 0, 1, getHeight());
                }
            }
        }

        const int stride = timeline.gridTicks();
        for (int t = 0; t < timeline.ticks(); t += stride)
        {
            const int x = xForTick (t);
            const bool beat = (t % errasynth::NotePattern::kPpq) == 0;
            g.setColour (kBody.withAlpha ((twoWeights && beat) ? beatAlpha : stepAlpha));
            g.fillRect (x, 0, 1, getHeight());
        }
    }

    inline void PianoRollPage::Grid::paintKeys (juce::Graphics& g)
    {
        g.setColour (kFieldBgDeep);
        g.fillRect (0, 0, kKeysW, getHeight());

        static const bool black[12] = { false, true, false, true, false, false, true, false, true, false, true, false };
        const int labelMode = UiSettings::get().rollKeyLabels();

        for (int pitch = kLowestPitch; pitch <= kHighestPitch; ++pitch)
        {
            const int y = yForPitch (pitch);
            const bool isBlack = black[pitch % 12];

            const int inset = rowH_ >= 4 ? 1 : 0;
            g.setColour (isBlack ? kKeyBlack : kKeyWhite);
            g.fillRect (2, y + inset, kKeysW - 4, rowH_ - 2 * inset);

            // A gutter key being held is drawn pressed: the accent fill and a
            // hairline, which is what a real key does with a finger on it. The
            // row itself glows in the grid (paintGrid), so the pitch is found
            // by the eye in both places the ear is using.
            if (pitch == auditionPitch_)
            {
                g.setColour (kAccentOsc.base.withAlpha (0.8f));
                g.fillRect (2, y + inset, kKeysW - 4, rowH_ - 2 * inset);
                g.setColour (ostheme::inkOn (kAccentOsc.base, juce::Colours::white, 0.5f));
                g.drawRect (2, y + inset, kKeysW - 4, rowH_ - 2 * inset, 1);
            }

            // FL's four modes: none, the root of each octave, every key, or the
            // white ones. Roots is the default because one letter per octave is
            // enough to find your place, where every row labelled is a wall of
            // text at 14px - the other three exist for people who want them.
            const bool wantLabel = labelMode == 2
                                    || (labelMode == 1 && pitch % 12 == 0)
                                    || (labelMode == 3 && ! isBlack);
            if (wantLabel && rowH_ >= kMinRowH)
            {
                // A white key can be recoloured to anything, and this legend was
                // a hard-coded near-black: on a dark key it vanished, which is
                // what the skin audit measured (recolour keyWhite and "C3" is
                // gone, with no pixel diff to show it because the pixels that
                // changed are the ones behind the text).
                g.setColour (isBlack ? juce::Colour (kKeyLabel)
                                     : ostheme::inkOn (kKeyWhite, juce::Colours::black, 0.7f));
                g.setFont (osui::valueFont (9.0f));
                g.drawText (PianoRollPage::noteName (pitch),
                            juce::Rectangle<int> (4, y, kKeysW - 8, rowH_),
                            juce::Justification::centredRight, false);
            }
        }
    }

    inline void PianoRollPage::Grid::paintNotes (juce::Graphics& g)
    {
        const auto& pat = proc_.notePattern();
        const bool shadow   = PianoRollPage::flag (UiSettings::rollShadowBit);
        const bool rounded  = PianoRollPage::flag (UiSettings::rollRoundedBit);
        const bool names    = PianoRollPage::flag (UiSettings::rollNoteNamesBit);
        const bool velocity = PianoRollPage::flag (UiSettings::rollVelocityBit);
        const float corner  = rounded ? 2.0f : 0.5f;

        // Which note the playhead is inside, while the transport rolls: the same
        // test the ear makes, and one outline is the whole of the feedback.
        const int ph = owner_.projectRolling() ? playheadX() : -1;

        for (int i = 0; i < pat.count; ++i)
        {
            const auto& n = pat.notes[i];
            const auto box = noteRect (n);
            auto r = box.reduced (box.getWidth() < 3 ? 0 : 1, rowH_ >= 5 ? 1 : 0).toFloat();

            if (shadow)
            {
                g.setColour (juce::Colours::black.withAlpha (0.18f));
                g.fillRoundedRectangle (r.translated (0.0f, 1.0f), corner);
            }

            g.setColour (kAccentOsc.base);
            g.fillRoundedRectangle (r, corner);

            // Velocity as brightness: a full-velocity note is the accent, a
            // quiet one reads dimmer. It is the only way the number is visible
            // without a second lane, and it costs one alpha.
            if (velocity)
            {
                g.setColour (juce::Colours::white.withAlpha (0.15f + 0.35f * n.velocity));
                g.fillRoundedRectangle (r.withHeight (r.getHeight() * 0.42f), corner);
            }

            // The pitch, where the note is wide enough to hold it. FL keeps note
            // names on the note, and it is what makes a long one readable at a
            // glance instead of by counting rows on the left.
            if (names && rowH_ >= kMinRowH && r.getWidth() > 36.0f)
            {
                g.setColour (ostheme::inkOn (kAccentOsc.base, juce::Colours::white, 0.72f));
                g.setFont (osui::valueFont (9.0f));
                g.drawText (PianoRollPage::noteName (n.pitch),
                            r.withTrimmedLeft (5.0f).toNearestInt(),
                            juce::Justification::centredLeft, false);
            }

            // Three states, one stroke each. A dragged selection is the
            // brightest thing on the page - the hand is holding it, and the
            // eye must never have to hunt for what it is holding. A plain
            // selection is next ("what the next keystroke hits"), and a note
            // the playhead is inside is last - both because it is transient
            // and because a note can be selected and sounding, and the held
            // state is the one that must win.
            const bool held = (drag_ == Drag::move || drag_ == Drag::clone)
                              && isSelected (errasynth::idOf (n));
            const bool resizing = drag_ == Drag::resize && i == dragIndex_;
            if (held || resizing)
            {
                g.setColour (ostheme::inkOn (kAccentOsc.base, juce::Colours::white, 0.95f));
                g.drawRoundedRectangle (r.expanded (1.0f), corner, 1.5f);
            }
            else if (isSelected (errasynth::idOf (n)))
            {
                g.setColour (ostheme::inkOn (kAccentOsc.base, juce::Colours::white, 0.5f));
                g.drawRoundedRectangle (r.expanded (0.5f), corner, 1.0f);
            }
            else if (ph >= 0 && (float) ph >= r.getX() && (float) ph < r.getRight())
            {
                g.setColour (ostheme::inkOn (kAccentOsc.base, juce::Colours::white, 0.85f));
                g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
            }
        }
    }

    inline void PianoRollPage::Grid::paintMarquee (juce::Graphics& g)
    {
        if (marquee_.isEmpty())
            return;
        // The band is drawn here rather than by a separate overlay component
        // because it only exists for the length of one drag, and a component
        // that lives for one drag is a component that has to be kept in step
        // with a grid that repaints under it.
        g.setColour (kAccentLfo.base.withAlpha (0.10f));
        g.fillRect (marquee_);
        g.setColour (kAccentLfo.base.withAlpha (0.65f));
        g.drawRect (marquee_.toFloat(), 1.0f);
    }

    inline void PianoRollPage::Grid::mouseDown (const juce::MouseEvent& e)
    {
        owner_.syncHistory();
        // The shortcuts live here, so a click arms them - and a click anywhere
        // else in the page means the inspector's business is done.
        grabKeyboardFocus();
        owner_.closeInspector();

        // No gesture is in flight until a branch below arms one. Every drag that
        // edits the pattern arms it; the read-only ones (pan, audition, marquee)
        // leave it false, so mouseUp files no undo entry for them.
        gestureValid_ = false;

        // Pan first, before anything reads a note: FL pans on the middle button
        // and on Shift+right-drag, and neither should be able to place a note by
        // accident.
        if (e.mods.isMiddleButtonDown()
            || (e.mods.isRightButtonDown() && e.mods.isShiftDown()))
        {
            drag_ = Drag::pan;
            panFrom_ = e.getPosition();
            panView_ = owner_.viewport_.getViewPosition();
            return;
        }

        // The gutter down the left is a keyboard, not a lane: a press plays the
        // row's pitch. Playing it is how a pitch is found by ear before the note
        // is drawn, and it is the page's way to sound one note at a time.
        if (e.x < kKeysW)
        {
            auditionPitch_ = juce::jlimit (kLowestPitch, kHighestPitch,
                                           kHighestPitch - (e.y / juce::jmax (1, rowH_)));
            drag_ = Drag::audition;
            audition (auditionPitch_, true);
            return;
        }

        auto& pat = proc_.notePattern();
        const int at = noteAt (e.getPosition());

        // The right button is the eraser, wherever it lands. A press on a note
        // takes that note out at once - "right-click deletes" is the whole of
        // what the button is here for - and arming the gesture means the drag
        // that follows keeps going, taking out every note the pointer crosses.
        // That is what "erase under the hand" is, and it is why the marquee had
        // to move to Ctrl: one button cannot be both, and a band is the less
        // frequent of the two.
#if JUCE_MAC
        // Control-click inspects a note. Never treat it as a destructive drag.
        if (e.mods.isCtrlDown())
        {
            drag_ = Drag::none;
            if (at >= 0) owner_.openInspectorFor (errasynth::idOf (pat.notes[at]));
            return;
        }
#endif
        if (e.mods.isPopupMenu())
        {
            gestureBase_ = pat;
            gestureValid_ = true;
            eraseLast_ = e.getPosition();

            if (at >= 0)
            {
                if (isSelected (errasynth::idOf (pat.notes[at])) && selectedCount() > 1)
                    eraseSelection (false);
                else
                {
                    noteVanished (pat.notes[at]);
                    pat.removeId (errasynth::idOf (pat.notes[at]));
                }
            }

            drag_ = Drag::erase;
            owner_.pushEdit (false);   // one undo entry per gesture, filed at mouseUp
            repaint();
            return;
        }

        if (at >= 0)
        {
            const auto r = noteRect (pat.notes[at]);

            // The length grip is the right quarter of a step, but it is not
            // allowed to swallow the note. A note only as wide as the grip would
            // be grip end to end, so a press anywhere on it could only ever
            // resize it - the note could not be moved at all. Below twice the
            // grip the grip gives up: a note that small is resized in the
            // inspector, not through a two-pixel target.
            const int grip = resizeGrip (r.getWidth());

            // Ctrl adds to the selection and starts nothing: a toggle, not a
            // gesture, so the band that follows a Ctrl press adds too.
            if (e.mods.isCommandDown())
            {
                toggleSelected (errasynth::idOf (pat.notes[at]));
                drag_ = Drag::none;
                repaint();
                return;
            }

            // Shift+drag on the body of a note clones. The whole selection is
            // taken - a press on an unselected note selects it first - so one
            // gesture clones a note or a phrase. The length grip still wins
            // when the press lands on it, so a long note can always be
            // lengthened - which is the one thing the clone would shadow.
            if (e.mods.isShiftDown() && e.x < r.getRight() - grip)
            {
                const auto id = errasynth::idOf (pat.notes[at]);
                if (! isSelected (id))
                    selectOnly (id);
                pruneSelection();

                cloneOrigin_.clear();
                clonePlaced_.clear();
                for (int i = 0; i < pat.count; ++i)
                    if (isSelected (errasynth::idOf (pat.notes[i])))
                        cloneOrigin_.push_back (pat.notes[i]);

                movePressTick_  = snapFor (e);
                movePressPitch_ = pitchAtY (e.y);
                gestureBase_ = pat;      // the undo floor: the originals, untouched
                gestureValid_ = true;
                drag_ = Drag::clone;
                return;
            }

            // The right-hand quarter of a note is its length grip - when the
            // note is wide enough to have one.
            if (grip > 0 && e.x >= r.getRight() - grip)
            {
                // A single note resizes; a selection of them moves, because
                // resizing a chord by its top note's grip would stretch every
                // voice by a different amount and the result is not a chord.
                if (isSelected (errasynth::idOf (pat.notes[at])) && selectedCount() > 1)
                {
                    beginMove (at, e);
                    repaint();
                    return;
                }
                drag_ = Drag::resize;
                dragIndex_ = at;
                gestureBase_ = pat;      // the undo floor: before the length moved
                gestureValid_ = true;
                repaint();
                return;
            }

            beginMove (at, e);
            repaint();
            return;
        }

        // ---- empty space ----------------------------------------------------
        //  Ctrl+left-drag is the band. It used to share the job with the right
        //  button, but the right button is the eraser now - and of the two, a
        //  band is the one that can be asked for deliberately, so it is the one
        //  that gets the modifier. Ctrl adds to what is already selected rather
        //  than replacing it.
        if (e.mods.isCommandDown())
        {
            drag_ = Drag::marquee;
            marquee_ = juce::Rectangle<int> (e.getPosition(), e.getPosition());
            marqueeBase_ = selection_;
            return;
        }

        // Left places exactly one note, honouring the chord stamp and the scale.
        // It does not start a brush - empty space has no drag gesture here, so a
        // press that lands a few pixels off a note places one note rather than
        // scribbling a run of them. A click that placed something selects it, so
        // the keystrokes that follow act on what the hand just put down.
        // The undo floor is taken before the note goes down: a placement is one
        // gesture, and Shift+draw grows it in the same gesture, so both halves
        // must undo together rather than the draw leaving a half-length note
        // behind on the way back.
        gestureBase_ = pat;
        gestureValid_ = true;

        clearSelection();
        const int start = snapFor (e);
        const int pitch = snapPitch (pitchAtY (e.y));
        placeNoteOrChord (start, pitch, lastLenTicks_, 0.8f);
        blip (pitch);                              // FL sounds the note it places

        const int placed = pat.indexOf (start, pitch);
        if (placed >= 0)
            selectOnly (errasynth::idOf (pat.notes[placed]));

        // Shift draws the length in the same gesture (FL's Shift+draw), but only
        // when a single note went down: there is no length to drag out of a
        // chord stamp, whose notes already know how long they are.
        drag_ = (e.mods.isShiftDown() && placed >= 0) ? Drag::draw : Drag::none;
        drawStart_ = placed >= 0 ? start : -1;
        drawPitch_ = placed >= 0 ? pitch : -1;
        owner_.pushEdit (false);   // the record is filed at mouseUp, one per gesture
        repaint();
    }

    inline void PianoRollPage::Grid::mouseDrag (const juce::MouseEvent& e)
    {
        if (owner_.syncHistory()) return;
        auto& pat = proc_.notePattern();

        // Sliding up and down the gutter plays it the way a keyboard does: the
        // note left behind stops as the new one starts, so only one is held.
        if (drag_ == Drag::audition)
        {
            const int p = juce::jlimit (kLowestPitch, kHighestPitch,
                                        kHighestPitch - (e.y / juce::jmax (1, rowH_)));
            if (p != auditionPitch_)
            {
                audition (auditionPitch_, false);
                auditionPitch_ = p;
                audition (p, true);
            }
            return;
        }

        if (drag_ == Drag::pan)
        {
            // Absolute, not incremental: the view is placed where the press
            // point says it should be, so a long drag cannot accumulate drift.
            owner_.viewport_.setViewPosition (panView_ - (e.getPosition() - panFrom_));
            return;
        }

        // Any gesture that is carrying something pages the view when the
        // pointer reaches the rim - the one difference between editing a
        // four-bar loop and editing a pattern twice the screen wide.
        if (drag_ == Drag::move || drag_ == Drag::marquee || drag_ == Drag::clone
            || drag_ == Drag::draw || drag_ == Drag::resize || drag_ == Drag::erase)
            owner_.edgeScrollIfNear (e.getPosition());

        // The eraser. Everything the pointer swept since the last frame goes,
        // which is also what makes the first frame of the drag cover the gap
        // between the press and wherever the hand has already reached.
        if (drag_ == Drag::erase)
        {
            if (eraseSwept (eraseLast_, e.getPosition()) > 0)
                owner_.pushEdit (false);   // one undo entry per gesture, filed at mouseUp
            eraseLast_ = e.getPosition();
            repaint();
            return;
        }

        if (drag_ == Drag::marquee)
        {
            marquee_ = juce::Rectangle<int> (e.getMouseDownPosition(), e.getPosition());
            applyMarquee();
            repaint();
            return;
        }

        if (drag_ == Drag::move)
        {
            applyMove (e);
            owner_.syncInspector();
            repaint();
            return;
        }

        // Shift+draw: the note placed at mouse-down grows to the tick under the
        // pointer. Tracked by identity, so it survives the list re-packing.
        if (drag_ == Drag::draw && drawStart_ >= 0)
        {
            const int at = pat.indexOf (drawStart_, drawPitch_);
            if (at >= 0)
            {
                const int len = juce::jmax (1, snapFor (e, true) - drawStart_);
                pat.setLength (at, len);
                owner_.dragReadout (&pat.notes[at]);
                owner_.pushEdit (false);   // one undo entry per gesture, filed at mouseUp
            }
            return;
        }

        // Shift+drag clone: the copies are the selection, rebuilt from the
        // press capture every frame - the same discipline the move uses, but
        // the originals stay put. Nothing exists while the delta is zero, so
        // a click that never dragged leaves no trace to clean up.
        if (drag_ == Drag::clone && ! cloneOrigin_.empty())
        {
            const int dT = snapFor (e) - movePressTick_;
            const int dP = pitchAtY (e.y) - movePressPitch_;
            if (dT == 0 && dP == 0)
                return;

            for (const auto& id : clonePlaced_)
                pat.removeId (id);
            clonePlaced_.clear();
            selection_.clear();

            for (auto o : cloneOrigin_)
            {
                o.start = juce::jlimit (0, errasynth::NotePattern::kMaxTicks - 1, o.start + dT);
                o.pitch = juce::jlimit (kLowestPitch, kHighestPitch, o.pitch + dP);
                if (pat.place (o))
                {
                    clonePlaced_.push_back (errasynth::idOf (o));
                    selection_.push_back (errasynth::idOf (o));
                }
            }
            // A single cloned note follows the ear the way a move does; a chord
            // does not, because five blips a frame is a chord the engine never
            // intended.
            if (cloneOrigin_.size() == 1 && ! clonePlaced_.empty())
                blip (juce::jlimit (kLowestPitch, kHighestPitch, cloneOrigin_[0].pitch + dP));
            owner_.pushEdit (false);   // one undo entry per gesture, filed at mouseUp
            return;
        }

        if (drag_ == Drag::resize && dragIndex_ >= 0 && dragIndex_ < pat.count)
        {
            const int len = juce::jmax (1, snapFor (e, true) - pat.notes[dragIndex_].start);
            pat.setLength (dragIndex_, len);
            owner_.dragReadout (&pat.notes[dragIndex_]);
            owner_.pushEdit (false);   // one undo entry per gesture, filed at mouseUp
            owner_.syncInspector();
            return;
        }
    }

    inline void PianoRollPage::Grid::mouseUp (const juce::MouseEvent& e)
    {
        if (owner_.syncHistory()) return;
        // Whatever the gutter was holding is released here - including the case
        // where the drag ended outside the component, which JUCE still routes
        // back to the component the press started on.
        if (auditionPitch_ >= 0)
        {
            audition (auditionPitch_, false);
            auditionPitch_ = -1;
        }
        stopBlip();

        // A Ctrl-click on empty space that never became a band deselects when
        // there was nothing selected to add to - the undo of the gesture that
        // selects, and a way back to nothing that does not need the keyboard.
        if (drag_ == Drag::marquee
            && e.getDistanceFromDragStart() < 4
            && marqueeBase_.empty())
            clearSelection();

        // The length a finished draw or resize settled on becomes the length
        // the next placed note starts with - FL behaviour, and the reason a
        // passage of eighths is eight clicks rather than eight click-drag-
        // release-adjust cycles.
        {
            auto& pat = proc_.notePattern();
            if (drag_ == Drag::draw && drawStart_ >= 0)
            {
                const int at = pat.indexOf (drawStart_, drawPitch_);
                if (at >= 0)
                    lastLenTicks_ = pat.notes[at].length;
            }
            else if (drag_ == Drag::resize && dragIndex_ >= 0 && dragIndex_ < pat.count)
                lastLenTicks_ = pat.notes[dragIndex_].length;
        }

        drag_ = Drag::none;
        dragIndex_ = -1;
        drawStart_  = drawPitch_  = -1;
        moveOrigin_.clear();
        cloneOrigin_.clear();
        clonePlaced_.clear();
        marqueeBase_.clear();
        marquee_ = {};

        // The gesture's single undo entry, filed here rather than on every frame
        // (see pushEditGesture). Before the readout is cleared, so the summary
        // the commit writes is the one the toolbar is left showing.
        if (gestureValid_)
        {
            owner_.pushEditGesture (gestureBase_);
            gestureValid_ = false;
        }

        owner_.dragReadout (nullptr);
        repaint();
    }

    inline void PianoRollPage::Grid::mouseWheelMove (const juce::MouseEvent& e,
                                                     const juce::MouseWheelDetails& wheel)
    {
        owner_.syncHistory();
        // Alt+wheel over a note is FL's velocity gesture: the pointer is already
        // on the note being changed, and the wheel is the one control that can
        // set a per-note number without a second lane in the layout.
        if (e.mods.isAltDown())
        {
            auto& pat = proc_.notePattern();
            const int at = noteAt (e.getPosition());
            if (at >= 0)
            {
                const float d = wheel.deltaY > 0.0f ? 0.05f : -0.05f;
                pat.notes[at].velocity = juce::jlimit (0.0f, 1.0f, pat.notes[at].velocity + d);
                owner_.pushEdit();
                owner_.syncInspector();
                return;
            }
        }

        // Ctrl zooms the step width, anchored on the pointer - which is the
        // whole reason the page needs the grid's tick maths rather than doing
        // its own.
        //
        // The row height used to be Ctrl+Shift here too. It is the grip at the
        // right edge now: a modifier on a wheel is a thing somebody has to tell
        // you about, and nobody had.
        if (e.mods.isCommandDown())
        {
            owner_.zoomCellWidth (wheel.deltaY > 0.0f ? 1 : -1, e.x);
            return;
        }

        // Everything else scrolls the view vertically, three rows per notch.
        //
        // Handled here rather than handed to the Viewport, because "let the
        // viewport have it" produced nothing at all: the event does travel up the
        // parent chain (Component::mouseWheelMove, juce_Component.cpp:2513), but
        // Viewport::useMouseWheelMoveIfNeeded() refuses a wheel when its scrollbars
        // are hidden (juce_Viewport.cpp:538-540, allowScrollingWithoutScrollbarV is
        // off by default). An earlier version of this comment blamed the bubble
        // instead; it is the scrollbar test that is doing the refusing.
        // This is the same idiom SampleZoneOverlay uses: read the sign, move by a
        // fixed step, let setViewPosition clamp.
        {
            const float delta = wheel.deltaY != 0.0f ? wheel.deltaY : -wheel.deltaX;

            if (delta != 0.0f)
            {
                auto pos = owner_.viewport_.getViewPosition();
                const int step = juce::jmax (8, owner_.grid_->rowHeight() * 3);
                pos.y += delta > 0.0f ? -step : step;
                owner_.viewport_.setViewPosition (pos);   // clamps, and refreshes the bar
            }
        }
    }

    inline void PianoRollPage::Grid::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (owner_.syncHistory()) return;
        if (e.x < kKeysW)
            return;

        // On a note: the inspector. That is the whole of what a double-click is
        // for - the four numbers a note has, editable, without a permanent lane
        // for a thing most notes never need touched.
        const int at = noteAt (e.getPosition());
        if (at >= 0)
        {
            owner_.openInspectorFor (errasynth::idOf (proc_.notePattern().notes[at]));
            return;
        }

        // On empty space, the first press of the double-click has already
        // placed a note (mouseDown ran before this did), so this half only
        // opens the box on it - which reads as one gesture, not two.
        const int start = snapFor (e);
        const int pitch = snapPitch (pitchAtY (e.y));
        const int placed = proc_.notePattern().indexOf (start, pitch);
        if (placed >= 0)
            owner_.openInspectorFor (errasynth::idOf (proc_.notePattern().notes[placed]));
    }

    // The keyboard. Everything here needs the grid to hold focus, and it grabs
    // it on any click - which is the whole of the plumbing, and the reason a
    // plugin can have shortcuts at all: a host only hands keys on when the
    // plugin's window is the one under the pointer.
    inline bool PianoRollPage::Grid::keyPressed (const juce::KeyPress& k)
    {
        owner_.syncHistory();
        if (owner_.copyPrompt_.isVisible() || owner_.savePrompt_.isVisible())
            return owner_.keyPressed (k);
        if (owner_.demo_.isVisible()) return true;
        const auto mods = k.getModifiers();
        const bool cmd  = mods.isCommandDown();   // Ctrl here, Cmd where it is Cmd

        if (k.isKeyCode (juce::KeyPress::deleteKey) || k.isKeyCode (juce::KeyPress::backspaceKey))
        {
            if (selectedCount() == 0)
                return false;
            eraseSelection();
            owner_.syncInspector();
            return true;
        }

        // Undo/redo live at the page, not the grid: the pattern is the thing
        // they restore, and the page owns its history. Ctrl+Shift+Z is bound
        // alongside Ctrl+Y because both hands exist.
        // JUCE wrappers may supply uppercase letters or Ctrl+Z/Y as 26/25.
        // Resolve these on the focused grid before the editor's global undo.
        int historyKey = k.getKeyCode();
        if (historyKey >= 'A' && historyKey <= 'Z') historyKey += 'a' - 'A';
        else if (historyKey >= 1 && historyKey <= 26) historyKey += 'a' - 1;
        if (cmd && mods.isAltDown() && (historyKey == 'z' || historyKey == 'y'))
            return false;
        if (cmd && historyKey == 'z')
        {
            if (mods.isShiftDown())
                owner_.redoPattern();
            else
                owner_.undoPattern();
            clearSelection();        // identities died with the pattern they named
            owner_.closeInspector();
            repaint();
            return true;
        }
        if (cmd && historyKey == 'y')
        {
            owner_.redoPattern();
            clearSelection();
            owner_.closeInspector();
            repaint();
            return true;
        }

        if (k.isKeyCode (juce::KeyPress::escapeKey))
        {
            if (proc_.projectPreviewActive())
            {
                owner_.setProjectRunning (false);
                return true;
            }
            clearSelection();
            owner_.closeInspector();
            repaint();
            return true;
        }

        if (cmd && k.isKeyCode ('a')) { selectAll(); repaint(); return true; }
        if (cmd && k.isKeyCode ('c')) { copySelection (false); return true; }
        if (cmd && k.isKeyCode ('x')) { copySelection (true);  return true; }
        if (cmd && k.isKeyCode ('v'))
        {
            const int before = proc_.notePattern().count;
            pasteClipboard (pasteTickUnderMouse());
            return proc_.notePattern().count != before;
        }
        // Ctrl+D duplicates; Ctrl+B is FL's key for the same thing, and both
        // are bound because which of the two a hand reaches for is a habit.
        if (cmd && (k.isKeyCode ('d') || k.isKeyCode ('b')))
        {
            const int before = proc_.notePattern().count;
            duplicateSelection();
            return proc_.notePattern().count != before;
        }

        // The arrows nudge: one snap unit across, one semitone up or down, an
        // octave with Shift. This is the gesture the tick model exists for - a
        // nudge no whole-step grid could express, and the one edit that turns
        // "the note is nearly right" into "the note is right".
        if (k.isKeyCode (juce::KeyPress::leftKey)  || k.isKeyCode (juce::KeyPress::rightKey)
            || k.isKeyCode (juce::KeyPress::upKey) || k.isKeyCode (juce::KeyPress::downKey))
        {
            if (selectedCount() == 0)
                return false;                      // nothing held: let the view scroll
            const int unit = juce::jmax (1, snapUnit());
            const int dt = k.isKeyCode (juce::KeyPress::leftKey)  ? -unit
                         : k.isKeyCode (juce::KeyPress::rightKey) ?  unit : 0;
            const int dp = k.isKeyCode (juce::KeyPress::upKey)
                             ? (mods.isShiftDown() ?  12 :  1)
                         : k.isKeyCode (juce::KeyPress::downKey)
                             ? (mods.isShiftDown() ? -12 : -1) : 0;
            nudgeSelection (dt, dp);
            owner_.syncInspector();
            return true;
        }

        return false;
    }

    inline void PianoRollPage::Grid::mouseMove (const juce::MouseEvent& e)
    {
        // Nothing on screen says a note's right edge is a grip, so the cursor
        // says it. The gutter gets one too, since it plays.
        auto cursor = juce::MouseCursor::NormalCursor;

        if (e.x < kKeysW)
        {
            cursor = juce::MouseCursor::PointingHandCursor;
        }
        else
        {
            const int at = noteAt (e.getPosition());
            if (at >= 0)
            {
                // The same grip rule the press uses, so the cursor cannot
                // promise a resize that a press would refuse to start. A narrow
                // note has no grip, so it shows the plain cursor.
                const auto r = noteRect (proc_.notePattern().notes[at]);
                const int grip = resizeGrip (r.getWidth());
                if (grip > 0 && e.x >= r.getRight() - grip)
                    cursor = juce::MouseCursor::LeftRightResizeCursor;
            }
        }

        setMouseCursor (cursor);
    }

    // ---- the selection -------------------------------------------------------

    inline void PianoRollPage::Grid::selectAll()
    {
        selection_.clear();
        auto& pat = proc_.notePattern();
        for (int i = 0; i < pat.count; ++i)
            selection_.push_back (errasynth::idOf (pat.notes[i]));
    }

    // Drops every id whose note is gone. Called at the top of anything that
    // reads the selection, so a delete in mid-gesture can never leave a stale
    // identity behind to be re-placed by accident.
    inline void PianoRollPage::Grid::pruneSelection()
    {
        selection_.erase (std::remove_if (selection_.begin(), selection_.end(),
                [this] (const errasynth::NoteId& id)
                { return ! proc_.notePattern().contains (id); }),
            selection_.end());
    }

    // A note has just been taken out of the pattern. Record where it was so the
    // next frames can fade it: noteRect() needs the note, and the note is about
    // to stop existing, which is exactly why this is called *before* the edit.
    //
    // Moves do not come through here on purpose - applyMove removes and re-places
    // every frame, and a ghost per frame would turn a drag into a smear.
    inline void PianoRollPage::Grid::noteVanished (const errasynth::Note& n)
    {
        if (ghosts_.size() >= kGhostMax)
            ghosts_.erase (ghosts_.begin());

        const auto box = noteRect (n);
        ghosts_.push_back ({ box.reduced (box.getWidth() < 3 ? 0 : 1, 1).toFloat(), 0.0f });

        if (! isTimerRunning())
            startTimerHz (60);
    }

    inline void PianoRollPage::Grid::timerCallback()
    {
        const float step = 1.0f / 60.0f;
        for (auto& gh : ghosts_)
            gh.age += step;

        ghosts_.erase (std::remove_if (ghosts_.begin(), ghosts_.end(),
                                       [this] (const Ghost& gh) { return gh.age >= kGhostLife; }),
                       ghosts_.end());

        if (ghosts_.empty())
            stopTimer();

        repaint();
    }

    inline void PianoRollPage::Grid::eraseSelection (bool recordUndo)
    {
        pruneSelection();
        auto& pat = proc_.notePattern();
        for (const auto& id : selection_)
        {
            const int at = pat.indexOf (id);
            if (at < 0)
                continue;
            noteVanished (pat.notes[at]);     // before it stops existing
            pat.removeId (id);
        }
        selection_.clear();
        owner_.pushEdit (recordUndo);
        repaint();
    }

    // The eraser's sweep. A drag reports its pointer once a frame, and a quick
    // one jumps tens of pixels between frames, so deleting "the note under the
    // pointer" would leave every note it skipped over standing and the stroke
    // would come out dotted. Intersect pixel centres with each box directly,
    // including when a long overview has one-pixel notes.
    inline int PianoRollPage::Grid::eraseSwept (juce::Point<int> from, juce::Point<int> to)
    {
        auto& pat = proc_.notePattern();
        std::vector<errasynth::NoteId> hit;

        const juce::Line<float> stroke (from.toFloat().translated (0.5f, 0.5f),
                                        to.toFloat().translated (0.5f, 0.5f));
        for (int i = 0; i < pat.count; ++i)
        {
            if (hitRect (pat.notes[i]).toFloat().intersects (stroke))
            {
                noteVanished (pat.notes[i]);   // before it stops existing
                hit.push_back (errasynth::idOf (pat.notes[i]));
            }
        }

        for (const auto& id : hit)
            pat.removeId (id);
        return (int) hit.size();
    }

    // The move. The notes are captured at the press; every drag rebuilds them
    // from that capture, so the move is always "the originals plus a delta" and
    // a wobbly hand cannot walk a note anywhere it did not mean to go.
    inline void PianoRollPage::Grid::beginMove (int index, const juce::MouseEvent& e)
    {
        auto& pat = proc_.notePattern();
        if (index < 0 || index >= pat.count)
            return;

        // Armed here rather than at the call site so both routes into a move -
        // the plain body press and the multi-selection grip press - file one
        // undo entry for the gesture.
        gestureBase_ = pat;
        gestureValid_ = true;

        const errasynth::NoteId id = errasynth::idOf (pat.notes[index]);

        // A press on an unselected note makes it the selection; a press on a
        // selected one keeps the selection and takes all of it along.
        if (! isSelected (id))
            selectOnly (id);
        pruneSelection();

        moveOrigin_.clear();
        for (int i = 0; i < pat.count; ++i)
            if (isSelected (errasynth::idOf (pat.notes[i])))
                moveOrigin_.push_back (pat.notes[i]);

        movePressTick_  = snapFor (e);
        movePressPitch_ = pitchAtY (e.y);
        drag_ = Drag::move;
    }

    inline void PianoRollPage::Grid::applyMove (const juce::MouseEvent& e)
    {
        auto& pat = proc_.notePattern();
        if (moveOrigin_.empty())
            return;

        int dT = snapFor (e) - movePressTick_;
        int dP = pitchAtY (e.y) - movePressPitch_;

        // Clamp the *delta*, not each note.
        //
        //  Clamping per note folds a selection onto the edge: the pattern is two
        //  bars, so a long drag reaches the end every time, and there two notes
        //  with the same pitch but different starts both land on the last tick -
        //  place() replaces one with the other and a note disappears without a
        //  word. The same happens against the top or bottom of the keyboard.
        //  Bounding the delta by the extremes of what is being moved keeps the
        //  selection's shape whatever the pointer does and costs no note.
        int loT = moveOrigin_[0].start, hiT = loT;
        int loP = moveOrigin_[0].pitch, hiP = loP;
        for (const auto& o : moveOrigin_)
        {
            loT = juce::jmin (loT, o.start);   hiT = juce::jmax (hiT, o.start);
            loP = juce::jmin (loP, o.pitch);   hiP = juce::jmax (hiP, o.pitch);
        }
        dT = juce::jlimit (-loT, juce::jmax (0, owner_.timeline_.ticks() - 1 - hiT), dT);
        dP = juce::jlimit (-loP, 127 - hiP, dP);

        // Every frame starts again from the pattern the gesture began with.
        //
        //  The old code took the notes out "at the position they started from",
        //  which is only true on the first frame: after that they have left their
        //  origin, removeAt() matches nothing, and the frame lays another copy
        //  down at the new spot instead of moving the last one - so a long drag
        //  wrote a trail of notes behind it, one per frame. That is not a
        //  near-miss, it is the model: a note's start is half of its identity
        //  (indexOf, NotePattern.h), so "the note that was at X" is only ever
        //  the note at X, and once the gesture has moved it there is no longer
        //  any such note to take out.
        //
        //  Rebuilding from the snapshot fixes that at the root and takes the
        //  collateral with it: a note the drag passes *over* goes back the moment
        //  the moving note steps off it, so only a drop that lands exactly on one
        //  replaces it, rather than every cell the pointer crossed on the way.
        if (gestureValid_)
            pat = gestureBase_;

        // A drag back to the origin must also restore the saved note order.
        if (gestureValid_ && dT == 0 && dP == 0)
        {
            selection_.clear();
            for (const auto& o : moveOrigin_)
                selection_.push_back (errasynth::idOf (o));
            owner_.pushEdit (false);
            return;
        }

        for (const auto& o : moveOrigin_)
            pat.removeAt (o.start, o.pitch);

        selection_.clear();
        for (const auto& o : moveOrigin_)
        {
            errasynth::Note n = o;
            n.start = juce::jlimit (0, errasynth::NotePattern::kMaxTicks - 1, o.start + dT);
            // Pitch snapping is a one-note concern: applied to a moved chord it
            // would fold every voice onto whatever the scale shares.
            n.pitch = juce::jlimit (0, 127,
                        moveOrigin_.size() == 1 ? snapPitch (o.pitch + dP) : o.pitch + dP);
            if (pat.place (n))
                selection_.push_back (errasynth::idOf (n));
        }

        // A single note being moved follows the ear - FL sounds every pitch it
        // passes - and the readout says where it landed. A chord does neither:
        // five blips a frame is noise, and a chord's whole point is its shape.
        if (moveOrigin_.size() == 1 && selection_.size() == 1)
        {
            const int at = pat.indexOf (selection_[0]);
            if (at >= 0)
            {
                blip (pat.notes[at].pitch);
                owner_.dragReadout (&pat.notes[at]);
            }
        }
        owner_.pushEdit (false);   // one undo entry per gesture, filed at mouseUp
    }

    inline void PianoRollPage::Grid::copySelection (bool alsoErase)
    {
        pruneSelection();
        auto& pat = proc_.notePattern();
        if (selection_.empty())
            return;

        clipboard_.clear();
        int earliest = errasynth::NotePattern::kMaxTicks;
        for (int i = 0; i < pat.count; ++i)
            if (isSelected (errasynth::idOf (pat.notes[i])))
            {
                clipboard_.push_back (pat.notes[i]);
                earliest = juce::jmin (earliest, pat.notes[i].start);
            }

        // Stored relative to the phrase's own first note. A copy that remembered
        // absolute positions would paste a chord back at bar one forever.
        for (auto& n : clipboard_)
            n.start -= earliest;

        if (alsoErase)
            eraseSelection();
    }

    inline void PianoRollPage::Grid::pasteClipboard (int atTick)
    {
        if (clipboard_.empty())
            return;
        auto& pat = proc_.notePattern();

        selection_.clear();
        for (const auto& n : clipboard_)
        {
            errasynth::Note c = n;
            c.start = juce::jlimit (0, errasynth::NotePattern::kMaxTicks - 1, atTick + n.start);
            if (pat.place (c))
                selection_.push_back (errasynth::idOf (c));
        }
        owner_.pushEdit();
        repaint();
    }

    inline void PianoRollPage::Grid::duplicateSelection()
    {
        pruneSelection();
        auto& pat = proc_.notePattern();
        if (selection_.empty())
            return;

        std::vector<errasynth::Note> picked;
        int lo = errasynth::NotePattern::kMaxTicks;
        int hi = 0;
        for (int i = 0; i < pat.count; ++i)
            if (isSelected (errasynth::idOf (pat.notes[i])))
            {
                picked.push_back (pat.notes[i]);
                lo = juce::jmin (lo, pat.notes[i].start);
                hi = juce::jmax (hi, pat.notes[i].start + pat.notes[i].length);
            }
        if (picked.empty())
            return;

        // The copy lands immediately after the selection, which is how a bar
        // becomes two without anyone counting steps to do it.
        const int span = juce::jmax (1, hi - lo);

        selection_.clear();
        for (const auto& n : picked)
        {
            errasynth::Note c = n;
            c.start = juce::jlimit (0, errasynth::NotePattern::kMaxTicks - 1, n.start + span);
            if (pat.place (c))
                selection_.push_back (errasynth::idOf (c));
        }
        owner_.pushEdit();
        repaint();
    }

    inline void PianoRollPage::Grid::nudgeSelection (int dTicks, int dPitch)
    {
        pruneSelection();
        auto& pat = proc_.notePattern();
        if (selection_.empty())
            return;

        std::vector<errasynth::Note> picked;
        for (int i = 0; i < pat.count; ++i)
            if (isSelected (errasynth::idOf (pat.notes[i])))
                picked.push_back (pat.notes[i]);

        for (const auto& n : picked)
            pat.removeAt (n.start, n.pitch);

        selection_.clear();
        for (const auto& n : picked)
        {
            errasynth::Note m = n;
            m.start = juce::jlimit (0, errasynth::NotePattern::kMaxTicks - 1, n.start + dTicks);
            m.pitch = juce::jlimit (0, 127, n.pitch + dPitch);
            if (pat.place (m))
                selection_.push_back (errasynth::idOf (m));
        }
        owner_.pushEdit();
        repaint();
    }

    inline void PianoRollPage::Grid::applyMarquee()
    {
        selection_ = marqueeBase_;
        auto& pat = proc_.notePattern();
        for (int i = 0; i < pat.count; ++i)
        {
            if (! noteRect (pat.notes[i]).intersects (marquee_))
                continue;
            const errasynth::NoteId id = errasynth::idOf (pat.notes[i]);
            if (! isSelected (id))
                selection_.push_back (id);
        }
    }

    // The paste anchor: where the pointer is, snapped. When the pointer is not
    // over the grid - a paste from a hand that has moved off to reach the key -
    // the pattern's start. A paste always answers "relative to what", and the
    // pointer is the answer a hand is already pointing at.
    inline int PianoRollPage::Grid::pasteTickUnderMouse() const
    {
        const juce::Point<int> p = getMouseXYRelative();
        if (p.x >= kKeysW && p.y >= 0 && p.y < getHeight())
            return snapTick (tickAtX (p.x), snapUnit());
        return 0;
    }

    // ---- the export chip ----------------------------------------------------

    inline void PianoRollPage::MidiChip::paint (juce::Graphics& g)
    {
        const auto r = getLocalBounds().toFloat();
        // neu::raised fills with the colour given when the neu style is off, so
        // the hover difference survives either style.
        neu::raised (g, r, 4.0f, hover_ ? kHeadingBg : kWidgetBg, 0.8f);

        g.setColour (kHeadingText);
        g.setFont (osui::valueFont (11.5f));
        // Plain ASCII on purpose. This target is compiled with /utf-8, which
        // sets the execution charset too - so a "\xe2\x86\x93" escape is not the
        // byte sequence it looks like, it is three separate code points, and the
        // chip comes out as "MIDI a[]" (seen in FL Studio on 2026-10-15).
        g.drawText ("MIDI", getLocalBounds(), juce::Justification::centred, false);
    }

    inline void PianoRollPage::MidiChip::mouseDown (const juce::MouseEvent&)
    {
        dragged_ = false;
    }

    inline void PianoRollPage::MidiChip::mouseDrag (const juce::MouseEvent& e)
    {
        // One drag, one file: the gesture is what starts the OS drag, and it
        // must not start a second one while the first is still being tracked.
        if (dragged_ || e.getDistanceFromDragStart() < 4)
            return;
        dragged_ = true;
        owner_.exportMidiAndDrag();
    }

    inline void PianoRollPage::MidiChip::mouseUp (const juce::MouseEvent&)
    {
        // A click that never became a drag asks where the file should go.
        if (! dragged_)
            owner_.exportMidiWithDialog();
        dragged_ = false;
    }

    // ---- the settings sheet ---------------------------------------------------

    // The rows, in order. `kind` picks how a row is drawn and changed: a group
    // heading, a switch, or one of the two cycling values. Kept out here rather
    // than inside the component because the page is what knows how to change
    // each one, and one table is what makes the two agree.
    namespace
    {
        enum SheetRowKind
        {
            sheetHeading = 0, sheetSwitch = 1, sheetContrast = 2, sheetKeyLabels = 3,
            sheetScaleRoot = 4, sheetScaleType = 5, sheetScaleDetect = 6,
            sheetSnap = 7, sheetChord = 8
        };

        struct RollSheetRow { int kind; int arg; const char* label; };

        // Grouped the way FL groups them, with two more groups than the first
        // cut had: scale (a display setting that is also a snapping rule) and
        // edit (the snap and the chord stamp, which are tools but persistent
        // ones). The detect row is the only action in the sheet; everything else
        // is a state.
        const RollSheetRow kRollSheetRows[] =
        {
            { sheetHeading,      0,                              "note display" },
            { sheetSwitch,       UiSettings::rollShadowBit,      "shadow" },
            { sheetSwitch,       UiSettings::rollRoundedBit,     "rounded corners" },
            { sheetSwitch,       UiSettings::rollNoteNamesBit,   "note names" },
            { sheetSwitch,       UiSettings::rollVelocityBit,    "velocity shading" },
            { sheetHeading,      0,                              "grid" },
            { sheetSwitch,       UiSettings::rollBlackRowsBit,   "shade black rows" },
            { sheetSwitch,       UiSettings::rollBeatShadingBit, "bar and beat lines" },
            { sheetSwitch,       UiSettings::rollInvertGridBit,  "invert the shading" },
            { sheetContrast,     0,                              "grid contrast" },
            { sheetHeading,      0,                              "keyboard" },
            { sheetKeyLabels,    0,                              "key labels" },
            { sheetHeading,      0,                              "view" },
            { sheetSwitch,       UiSettings::rollFollowBit,      "follow the playhead" },
        };

        constexpr int kRollSheetRowCount = (int) (sizeof (kRollSheetRows) / sizeof (kRollSheetRows[0]));
    }

    inline int PianoRollPage::SettingsSheet::totalHeight()
    {
        return kPad * 2 + kRollSheetRowCount * kRowH;
    }

    inline int PianoRollPage::SettingsSheet::rowAt (juce::Point<int> p) const
    {
        const int y = p.y - kPad;
        if (y < 0)
            return -1;
        const int i = y / kRowH;
        return (i >= 0 && i < kRollSheetRowCount) ? i : -1;
    }

    inline void PianoRollPage::SettingsSheet::paint (juce::Graphics& g)
    {
        // A panel rather than a system menu: the inset the toolbar uses, so it
        // reads as part of this page instead of a popup that landed on it.
        neu::inset (g, getLocalBounds().toFloat().reduced (0.5f), 5.0f, kWidgetBg, 0.9f);
        g.setColour (kBody.withAlpha (0.35f));
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 5.0f, 0.5f);

        const auto& s = UiSettings::get();

        for (int i = 0; i < kRollSheetRowCount; ++i)
        {
            const auto& row = kRollSheetRows[i];
            auto r = juce::Rectangle<int> (kPad, kPad + i * kRowH, getWidth() - kPad * 2, kRowH);

            if (row.kind == sheetHeading)
            {
                // A rule and a small caption, the way the dock labels its bands:
                // enough to group, not enough to look like a control.
                g.setColour (kOffText);
                g.setFont (osui::valueFont (10.0f));
                g.drawText (juce::String (row.label).toUpperCase(), r.withTrimmedLeft (6),
                            juce::Justification::centredLeft, false);
                g.setColour (kBody.withAlpha (0.22f));
                g.fillRect (r.withY (r.getBottom() - 1).withHeight (1));
                continue;
            }

            if (i == hover_)
            {
                g.setColour (kHeadingBg.withAlpha (0.55f));
                g.fillRoundedRectangle (r.toFloat().reduced (1.0f, 1.0f), 3.0f);
            }

            g.setColour (kHeadingText);
            g.setFont (osui::valueFont (11.5f));
            g.drawText (juce::String (row.label), r.withTrimmedLeft (6).withTrimmedRight (74),
                        juce::Justification::centredLeft, false);

            bool on = false;
            juce::String value;
            switch (row.kind)
            {
                case sheetSwitch:
                    on = s.rollFlag ((UiSettings::RollFlag) row.arg);
                    value = on ? "on" : "off";
                    break;
                case sheetContrast:     value = PianoRollPage::contrastName (s.rollContrast()); break;
                case sheetKeyLabels:    value = PianoRollPage::keyLabelName (s.rollKeyLabels()); break;
                case sheetScaleRoot:    value = PianoRollPage::scaleRootName (s.rollScaleRoot()); break;
                case sheetScaleType:    value = PianoRollPage::scaleTypeName (s.rollScaleType()); break;
                case sheetScaleDetect:  value = "go"; break;
                case sheetSnap:         value = PianoRollPage::snapName (s.rollSnap()); break;
                case sheetChord:        value = PianoRollPage::chordName (s.rollChord()); break;
                default:                break;
            }

            g.setColour (on ? kHeadingText : kOffText);
            g.drawText (value, r.withTrimmedRight (6), juce::Justification::centredRight, false);
        }
    }

    inline void PianoRollPage::SettingsSheet::mouseDown (const juce::MouseEvent& e)
    {
        const int i = rowAt (e.getPosition());
        if (i < 0)
            return;

        const auto& row = kRollSheetRows[i];
        auto& s = UiSettings::get();

        switch (row.kind)
        {
            case sheetSwitch:
                s.setRollFlag ((UiSettings::RollFlag) row.arg,
                               ! s.rollFlag ((UiSettings::RollFlag) row.arg));
                break;
            case sheetContrast:     s.setRollContrast   ((s.rollContrast()   + 1) % 3);  break;
            case sheetKeyLabels:    s.setRollKeyLabels  ((s.rollKeyLabels()  + 1) % 4);  break;
            case sheetScaleRoot:    s.setRollScaleRoot  ((s.rollScaleRoot() + 1) % 12);  break;
            case sheetScaleType:    s.setRollScaleType  ((s.rollScaleType() + 1) % roll::kScaleCount); break;
            case sheetScaleDetect:  owner_.detectScaleFromPattern(); break;
            case sheetSnap:         s.setRollSnap       ((s.rollSnap()       + 1) % 6);  break;
            case sheetChord:        s.setRollChord      ((s.rollChord()      + 1) % roll::kChordCount); break;
            default:                return;      // a heading is a label, not a control
        }

        repaint();
        owner_.repaint();          // every switch here is a branch in the page's paint
        owner_.updateReadout();    // ... and three of them show in the readout
    }

    inline void PianoRollPage::SettingsSheet::mouseMove (const juce::MouseEvent& e)
    {
        const int i = rowAt (e.getPosition());
        const int h = (i >= 0 && kRollSheetRows[i].kind != sheetHeading) ? i : -1;
        if (h != hover_)
        {
            hover_ = h;
            repaint();
        }
    }

    inline juce::File PianoRollPage::writeMidiFile (juce::String& whyNot) const
    {
        auto dir = ErraSynthAudioProcessor::generatedMidiDir();
        if (! dir.isDirectory() && dir.createDirectory().failed())
        {
            whyNot = "could not create " + dir.getFullPathName();
            return {};
        }

        // The writer and the name both live in NoteSequencer.h, so this page and
        // the port's `pattern export` produce the same file for the same edit.
        return errasynth::exportPatternMidi (proc_.notePattern(), dir, whyNot);
    }

    inline void PianoRollPage::exportMidiAndDrag()
    {
        juce::String whyNot;
        const juce::File out = writeMidiFile (whyNot);

        if (! out.existsAsFile())
        {
            // The same trail the REC page's drag writes: a gesture that produced
            // no file and a gesture that produced a file nobody accepted are
            // otherwise indistinguishable from the outside.
            if (moddrag::traceEnabled())
                moddrag::trace ("pianoroll drag refused " + whyNot);
            hint_.setText ("nothing to export: " + whyNot, juce::dontSendNotification);
            return;
        }

        if (moddrag::traceEnabled())
            moddrag::trace ("pianoroll drag " + out.getFullPathName()
                            + " bytes=" + juce::String (out.getSize()));

        // No status line. A drag that worked is its own answer - the file is
        // under the pointer - and "dragging pattern_2026…" said what the hand
        // was already doing.

        // The native drag, owned by the OS from here on - the same call the
        // sample editor and the REC page use (Visualisers.h:5409).
        juce::DragAndDropContainer::performExternalDragDropOfFiles (
            { out.getFullPathName() }, false, &chip_);
    }

    inline void PianoRollPage::exportMidiWithDialog()
    {
        auto dir = ErraSynthAudioProcessor::generatedMidiDir();
        if (! dir.isDirectory() && dir.createDirectory().failed())
        {
            hint_.setText ("could not create " + dir.getFullPathName(), juce::dontSendNotification);
            return;
        }

        const auto snapshot = std::make_shared<const errasynth::NotePattern> (proc_.notePattern());
        if (snapshot->count <= 0)
        {
            hint_.setText ("nothing to export: the pattern is empty", juce::dontSendNotification);
            return;
        }

        chooser_ = std::make_unique<juce::FileChooser> (
            "Export the pattern as MIDI", errasynth::patternMidiFile (dir), "*.mid;*.midi");

        //  The callback outlives this function and may outlive the page (a host
        //  can close the editor with the dialog open), so the page is reached
        //  through a SafePointer rather than a bare this.
        juce::Component::SafePointer<PianoRollPage> safe (this);

        chooser_->launchAsync (juce::FileBrowserComponent::saveMode
                                | juce::FileBrowserComponent::canSelectFiles,
                               [safe, snapshot] (const juce::FileChooser& fc)
        {
            if (safe == nullptr || safe->chooser_.get() != &fc)
                return;

            juce::File out = fc.getResult();
            if (out == juce::File{})
                return;                                  // cancelled

            confirmExport (*safe, out, "mid;midi",
                [safe, snapshot, out, chooser = &fc] (auto mode) mutable
                {
                    if (! safe || safe->chooser_.get() != chooser) return;
                    juce::String whyNot;
                    if (! errasynth::saveSelectedMidi (*snapshot, out, whyNot, mode))
                        safe->hint_.setText (whyNot, juce::dontSendNotification);
                });
        });
    }
}
