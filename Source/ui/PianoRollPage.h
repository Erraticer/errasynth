#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <memory>

// Named rather than reached for, for the same reason RecordingPage.h names it:
// this page reads and writes the pattern the processor owns, so it needs the
// processor's definition and not whichever view below happened to pull it in.
#include "../PluginProcessor.h"
#include "../NotePattern.h"
#include "ErraSynthTheme.h"
#include "ModDrag.h"                // osui::moddrag::trace - the drag trail the REC page also writes
#include "NeuStyle.h"               // neu::inset - the toolbar channel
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
//  Two decisions worth naming, both from the plan's "交互形态未定" (it is a
//  design decision, not a constraint):
//
//    - The grid is a *step* grid, sixteen steps to the pattern by default and
//      four steps to the beat, because that is the resolution the scheduler
//      speaks and the one a host's ppq divides without a remainder.
//    - A cell holds one note, so a click toggles it. Dragging over empty cells
//      paints; dragging the right-hand fifth of a note changes its length. No
//      velocity lane yet - every note carries 0.8 until a gesture asks for
//      something else, and the field is in the data for when it does.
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
        explicit PianoRollPage (ErraSynthAudioProcessor& p);

        // The editor's 30 Hz timer. Re-reads the pattern when its revision moved
        // (the port, a project load, or another page wrote it) and advances the
        // playhead while the transport rolls.
        void syncFromEngine();

        // Open or close the settings sheet - the toolbar's SET button opens it,
        // the dismiss layer and any row that closes it take it away again.
        void showSettings (bool on);
        bool settingsOpen() const { return sheet_.isVisible(); }

        void refreshSkinColours() override;
        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        // ---- geometry, shared by the grid's paint and its hit test ----------
        static constexpr int kRowH   = 14;   // one semitone
        static constexpr int kMinCellW = 18;   // the narrowest one step may be drawn
        static constexpr int kKeysW  = 46;   // the piano gutter on the left
        static constexpr int kBarH   = 40;
        static constexpr int kBtnW   = 40;
        static constexpr int kChipW  = 64;
        static constexpr int kLowestPitch = 0;
        static constexpr int kHighestPitch = 127;

        class Grid;

        // ---- the scrolling grid ---------------------------------------------
        class Grid : public juce::Component
        {
        public:
            Grid (PianoRollPage& owner, ErraSynthAudioProcessor& proc)
                : owner_ (owner), proc_ (proc) {}

            void refresh();                    // re-size from the pattern, repaint

            // How wide one step is drawn. Derived from the width the page has
            // rather than fixed, so the grid fills the editor instead of leaving
            // its right half empty; the floor keeps 32 steps legible.
            void setCellWidth (int w)
            {
                w = juce::jmax (kMinCellW, w);
                if (w == cellW_)
                    return;
                cellW_ = w;
                refresh();
            }
            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseDrag (const juce::MouseEvent&) override;
            void mouseUp (const juce::MouseEvent&) override;
            void mouseMove (const juce::MouseEvent&) override;
            void mouseWheelMove (const juce::MouseEvent&,
                                 const juce::MouseWheelDetails&) override;

            int  playheadX() const;

        private:
            // Which cell is under a point, or -1 in the key gutter / outside.
            bool cellAt (juce::Point<int> p, int& step, int& pitch) const
            {
                if (p.x < kKeysW)
                    return false;
                step  = (p.x - kKeysW) / cellW_;
                pitch = kHighestPitch - (p.y / kRowH);
                if (step < 0 || step >= proc_.notePattern().clampedLength())
                    return false;
                if (pitch < kLowestPitch || pitch > kHighestPitch)
                    return false;
                return true;
            }

            // Where a note's box is, in this component's coordinates.
            juce::Rectangle<int> noteRect (const errasynth::Note& n) const
            {
                const int x = kKeysW + n.step * cellW_;
                const int y = (kHighestPitch - n.pitch) * kRowH;
                return { x, y, n.length * cellW_, kRowH };
            }

            void paintKeys (juce::Graphics& g);
            void paintGrid (juce::Graphics& g);
            void paintNotes (juce::Graphics& g);

            PianoRollPage& owner_;
            ErraSynthAudioProcessor& proc_;

            enum class Drag { none, paint, erase, resize, audition, pan, clone, draw };
            Drag drag_ = Drag::none;
            int  dragIndex_ = -1;
            int  auditionPitch_ = -1;   // the gutter key being held, or -1
            // Shift+clone and Shift+draw both track their subject by *cell*, not
            // by index: every edit re-sorts the note list, so an index taken at
            // mouse-down is stale by the first drag.
            int  cloneStep_ = -1, clonePitch_ = -1;
            float cloneVel_ = 0.8f;
            int  cloneLen_ = 1;
            int  drawStep_ = -1, drawPitch_ = -1;
            // Middle-drag (or Shift+right-drag) pans. The press point in this
            // component and the view position it was taken at are both kept, so
            // the pan is absolute rather than a sum of deltas that drift.
            juce::Point<int> panFrom_, panView_;
            int  cellW_ = 24;

            // Play a pitch the way the port's `note` command does - through the
            // engine's own keyboard state, which is what the audio thread reads.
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
            void mouseDown (const juce::MouseEvent&) override { owner_.showSettings (false); }

        private:
            PianoRollPage& owner_;
            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Dismisser)
        };

        // ---- page internals --------------------------------------------------
        void pushEdit();                       // store + publish + repaint
        void applyCellWidth();                 // derive the step width and re-lay the grid
        void followPlayhead (int x);            // page the view along while playing
        void setPatternLength (int steps);
        void setSwing (float amount);
        void clearPattern();
        void updateButtons();
        void updateReadout();

        // Writes the pattern to a .mid under Generated\. Returns a File that
        // does not exist when it failed; `whyNot` then says why.
        juce::File writeMidiFile (juce::String& whyNot) const;
        void exportMidiAndDrag();
        void exportMidiAndReport();

        // Two rows of discrete buttons, so no new widget type and no slider
        // geometry to get wrong: length and swing are the only two pattern-wide
        // numbers, and four choices each is the whole of what they need.
        static void dress (juce::TextButton& b, bool on);

        // The sheet reads these on every paint rather than caching them: they
        // are three reads behind an inline, and a cached copy would be one more
        // thing able to disagree with the file the sheet just wrote.
        static bool flag (UiSettings::RollFlag f);
        static float contrastGain();
        static juce::String contrastName (int v);
        static juce::String keyLabelName (int v);
        static juce::String noteName (int pitch);   // one author for the spelling of a pitch

        ErraSynthAudioProcessor& proc_;

        juce::Viewport viewport_;
        std::unique_ptr<Grid> grid_;
        MidiChip chip_;
        SettingsSheet sheet_;
        Dismisser     dismisser_;

        juce::TextButton len8_  { "8" };
        juce::TextButton len16_ { "16" };
        juce::TextButton len32_ { "32" };
        juce::TextButton sw0_   { "0%" };
        juce::TextButton sw25_  { "25%" };
        juce::TextButton sw50_  { "50%" };
        juce::TextButton sw75_  { "75%" };
        juce::TextButton clear_ { "CLEAR" };
        juce::TextButton play_  { "PLAY" };
        juce::TextButton set_   { "SET" };
        juce::Label      readout_;
        juce::Label      hint_;

        juce::uint32 lastRev_ = 0xffffffffu;
        int   lastPlayX_ = -1;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoRollPage)
    };

    // ========================================================================
    //  implementation
    // ========================================================================
    inline PianoRollPage::PianoRollPage (ErraSynthAudioProcessor& p)
        : proc_ (p), chip_ (*this), sheet_ (*this), dismisser_ (*this)
    {
        // The grid scrolls both ways: pitches down (always more than fit), steps
        // across (not at 32 steps in this width, but the Viewport is what keeps
        // that true if the pattern ceiling ever grows).
        viewport_.setScrollBarsShown (true, true);
        viewport_.setScrollBarThickness (10);
        grid_ = std::make_unique<Grid> (*this, proc_);
        viewport_.setViewedComponent (grid_.get(), false);
        addAndMakeVisible (viewport_);

        for (auto* b : { &len8_, &len16_, &len32_, &sw0_, &sw25_, &sw50_, &sw75_,
                         &clear_, &play_, &set_ })
        {
            dress (*b, false);
            addAndMakeVisible (*b);
        }

        len8_.setTooltip  ("Eight steps");
        len16_.setTooltip ("Sixteen steps - the default");
        len32_.setTooltip ("Thirty-two steps");
        len8_.onClick  = [this] { setPatternLength (8);  };
        len16_.onClick = [this] { setPatternLength (16); };
        len32_.onClick = [this] { setPatternLength (32); };

        sw0_.setTooltip  ("Straight sixteenths");
        sw25_.setTooltip ("A quarter of a step late on the off-beats");
        sw50_.setTooltip ("Half a step late - a heavy shuffle");
        sw75_.setTooltip ("Three quarters - a long-short lilt");
        sw0_.onClick  = [this] { setSwing (0.0f);   };
        sw25_.onClick = [this] { setSwing (0.25f);  };
        sw50_.onClick = [this] { setSwing (0.5f);   };
        sw75_.onClick = [this] { setSwing (0.75f);  };

        clear_.setTooltip ("Remove every note in the pattern");
        clear_.onClick = [this] { clearPattern(); };

        play_.setTooltip ("Start or stop the internal clock. A host's transport "
                          "drives the pattern instead whenever one is connected.");
        play_.onClick = [this] { proc_.setInternalRunning (! proc_.internalRunning()); updateButtons(); };

        set_.setTooltip ("Display options for the grid");
        set_.onClick = [this] { showSettings (! settingsOpen()); };

        addAndMakeVisible (chip_);

        // Both start hidden: the sheet joins the layout only when SET opens it.
        // The dismiss layer sits under the sheet so the sheet stays clickable,
        // and over everything else so a click anywhere else closes it.
        addChildComponent (sheet_);
        addChildComponent (dismisser_);

        readout_.setFont (osui::valueFont (12.5f));
        readout_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (readout_);

        hint_.setFont (osui::valueFont (11.0f));
        hint_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (hint_);

        refreshSkinColours();
        lastRev_ = proc_.notePatternRevision();
        grid_->refresh();
        updateButtons();
        updateReadout();

        // Park the view on the middle of the keyboard. A grid that opened on
        // MIDI note 127 would look empty and be right - the notes would be below
        // the fold, which reads as "nothing happened".
        viewport_.setViewPosition (0, (kHighestPitch - 79) * kRowH);
    }

    inline void PianoRollPage::refreshSkinColours()
    {
        ostheme::skinColour (readout_, juce::Label::textColourId, kHeadingText);
        ostheme::skinColour (hint_,    juce::Label::textColourId, kOffText);
        for (auto* b : { &len8_, &len16_, &len32_, &sw0_, &sw25_, &sw50_, &sw75_,
                         &clear_, &play_, &set_ })
            dress (*b, false);
        updateButtons();
        sheet_.repaint();          // the sheet is drawn from the same skin colours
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
        viewport_.setBounds (r);
        applyCellWidth();

        auto b = bar.reduced (6, 6);

        len8_.setBounds  (b.removeFromLeft (kBtnW));
        b.removeFromLeft (osui::metrics::kGapHair);
        len16_.setBounds (b.removeFromLeft (kBtnW));
        b.removeFromLeft (osui::metrics::kGapHair);
        len32_.setBounds (b.removeFromLeft (kBtnW));
        b.removeFromLeft (osui::metrics::kGapBand);

        sw0_.setBounds  (b.removeFromLeft (kBtnW + 8));
        b.removeFromLeft (osui::metrics::kGapHair);
        sw25_.setBounds (b.removeFromLeft (kBtnW + 8));
        b.removeFromLeft (osui::metrics::kGapHair);
        sw50_.setBounds (b.removeFromLeft (kBtnW + 8));
        b.removeFromLeft (osui::metrics::kGapHair);
        sw75_.setBounds (b.removeFromLeft (kBtnW + 8));
        b.removeFromLeft (osui::metrics::kGapGroup);

        clear_.setBounds (b.removeFromLeft (kBtnW + 20));
        b.removeFromLeft (osui::metrics::kGapHair);
        play_.setBounds  (b.removeFromLeft (kBtnW + 20));
        b.removeFromLeft (osui::metrics::kGapHair);
        set_.setBounds   (b.removeFromLeft (kBtnW + 4));

        // The export chip is pinned right, and the readout takes what is left -
        // the chip is the one thing that must not be squeezed below its label.
        chip_.setBounds (b.removeFromRight (kChipW).reduced (0, 2));
        b.removeFromRight (osui::metrics::kGapGroup);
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

    inline void PianoRollPage::pushEdit()
    {
        proc_.notePatternChanged();   // snapshot for the audio thread, +revision for pollers
        lastRev_ = proc_.notePatternRevision();
        applyCellWidth();             // a shorter pattern means wider steps
        grid_->refresh();
        updateButtons();
        updateReadout();
    }

    // The step width is derived, not fixed.
    //
    //  A 16-step pattern at a fixed 24px is 384px of grid on a 1060px page: the
    //  right half of the ROLL tab is empty, and it reads as a half-built page
    //  rather than as a four-bar loop. Growing the steps to fill the width is
    //  also the one fix that does not touch a layout constant - the plan's §3.2
    //  rule, and the reason kMinCellW is a floor rather than kCellW a value.
    inline void PianoRollPage::applyCellWidth()
    {
        const int steps = juce::jmax (1, proc_.notePattern().clampedLength());
        const int avail = juce::jmax (kMinCellW * steps,
                                      viewport_.getMaximumVisibleWidth() - kKeysW);
        grid_->setCellWidth (avail / steps);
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

    inline void PianoRollPage::setPatternLength (int steps)
    {
        proc_.notePattern().length = juce::jlimit (1, errasynth::NotePattern::kMaxSteps, steps);
        proc_.notePattern().normalise();      // notes past a shorter end are dropped
        pushEdit();
    }

    inline void PianoRollPage::setSwing (float amount)
    {
        proc_.notePattern().swing = juce::jlimit (0.0f, 1.0f, amount);
        pushEdit();
    }

    inline void PianoRollPage::clearPattern()
    {
        // Silence first, then forget: a note already sounding would otherwise
        // ring out its own length after the grid had been emptied, which reads
        // as "clear did nothing".
        proc_.noteSequencer().requestAllNotesOff();
        proc_.notePattern().clear();
        pushEdit();
    }

    inline void PianoRollPage::updateButtons()
    {
        const auto& pat = proc_.notePattern();
        const int len = pat.clampedLength();
        dress (len8_,  len == 8);
        dress (len16_, len == 16);
        dress (len32_, len == 32);

        const float sw = pat.clampedSwing();
        const auto selectedSwing = [sw] (float v) { return std::abs (sw - v) < 0.01f; };
        dress (sw0_,  selectedSwing (0.0f));
        dress (sw25_, selectedSwing (0.25f));
        dress (sw50_, selectedSwing (0.5f));
        dress (sw75_, selectedSwing (0.75f));

        // The transport button only means something without a host; with one it
        // would be a second, disagreeing transport. It is shown greyed rather
        // than hidden so the row does not reflow when a host is connected.
        const bool hostClock = proc_.hostClockAvailable();
        play_.setEnabled (! hostClock);
        play_.setButtonText (proc_.internalRunning() ? "STOP" : "PLAY");
        dress (play_, ! hostClock && proc_.internalRunning());

        clear_.setEnabled (pat.count > 0);
        dress (set_, settingsOpen());
    }

    inline void PianoRollPage::updateReadout()
    {
        const auto& pat = proc_.notePattern();
        juce::String s;
        s << pat.count << (pat.count == 1 ? " note" : " notes")
          << "  |  " << pat.clampedLength() << " steps"
          << "  |  swing " << juce::String (juce::roundToInt (pat.clampedSwing() * 100.0f)) << "%";

        if (proc_.hostClockAvailable())
            s << "  |  host clock";
        else
            s << "  |  internal " << juce::String (proc_.internalBpm(), 0) << " bpm";

        readout_.setText (s, juce::dontSendNotification);
        hint_.setText (pat.count == 0
                           ? "click a cell to place a note, drag to paint, drag a note's right edge to lengthen it"
                           : "drag the MIDI chip into a DAW, or click it to write the file",
                       juce::dontSendNotification);
    }

    inline void PianoRollPage::syncFromEngine()
    {
        const auto rev = proc_.notePatternRevision();
        if (rev != lastRev_)
        {
            lastRev_ = rev;
            applyCellWidth();      // the port or a project load may have changed the length
            grid_->refresh();
            updateButtons();
            updateReadout();
        }

        if (proc_.transportPlaying())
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
        else if (lastPlayX_ >= 0)
        {
            lastPlayX_ = -1;
            grid_->repaint();          // the last outline comes off with it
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
        static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        juce::String s (names[pitch % 12 < 0 ? 0 : pitch % 12]);
        s << (pitch / 12 - 1);                 // MIDI 60 = C4
        return s;
    }

    inline void PianoRollPage::showSettings (bool on)
    {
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
        b.setColour (juce::TextButton::buttonColourId,  on ? kHeadingBg : kWidgetBg.withAlpha (0.9f));
        b.setColour (juce::TextButton::textColourOffId, on ? kHeadingText : kOffText);
    }

    // ---- the grid -----------------------------------------------------------

    inline void PianoRollPage::Grid::refresh()
    {
        const auto& pat = proc_.notePattern();
        const int w = kKeysW + juce::jmax (1, pat.clampedLength()) * cellW_;
        const int h = (kHighestPitch - kLowestPitch + 1) * kRowH;
        if (getWidth() != w || getHeight() != h)
            setSize (w, h);
        repaint();
    }

    inline int PianoRollPage::Grid::playheadX() const
    {
        const auto& pat = proc_.notePattern();
        const double patLen = pat.patternLengthPpq();
        if (patLen <= 0.0)
            return kKeysW;
        double pos = std::fmod (proc_.sequencerPpq(), patLen);
        if (pos < 0.0)
            pos += patLen;
        const double stepF = pos / errasynth::NotePattern::stepPpq();
        return kKeysW + juce::jlimit (0, juce::jmax (1, pat.clampedLength()) * cellW_,
                                      (int) std::lround (stepF * cellW_));
    }

    inline void PianoRollPage::Grid::paint (juce::Graphics& g)
    {
        paintGrid (g);
        paintKeys (g);
        paintNotes (g);

        // The playhead, over everything, only while something is running.
        if (proc_.transportPlaying())
        {
            const int x = playheadX();
            g.setColour (kDanger.withAlpha (0.85f));
            g.fillRect (x, 0, 2, getHeight());
        }
    }

    inline void PianoRollPage::Grid::paintGrid (juce::Graphics& g)
    {
        const auto& pat = proc_.notePattern();
        const int steps = pat.clampedLength();
        const float gain = PianoRollPage::contrastGain();

        g.fillAll (kPlotBg);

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
                const int y = (kHighestPitch - pitch) * kRowH;
                g.setColour (juce::Colours::black.withAlpha (juce::jmin (0.4f, 0.10f * gain)));
                g.fillRect (kKeysW, y, steps * cellW_, kRowH);
            }
        }

        // Row lines.
        g.setColour (kBody.withAlpha (juce::jmin (0.5f, 0.18f * gain)));
        for (int pitch = kLowestPitch; pitch <= kHighestPitch + 1; ++pitch)
        {
            const int y = (kHighestPitch - pitch) * kRowH;
            g.fillRect (kKeysW, y, steps * cellW_, 1);
        }

        // Column lines: every step faint, every beat (four steps) solid, so the
        // bar structure is visible without counting. Turning the two weights off
        // leaves one weight for everything, which is the "I just want a grid"
        // case rather than a mistake.
        const bool twoWeights = PianoRollPage::flag (UiSettings::rollBeatShadingBit);
        for (int s = 0; s <= steps; ++s)
        {
            const int x = kKeysW + s * cellW_;
            const bool beat = (s % errasynth::NotePattern::kStepsPerBeat) == 0;
            const float a = (twoWeights && beat) ? 0.42f : 0.16f;
            g.setColour (kBody.withAlpha (juce::jmin (0.6f, a * gain)));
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
            const int y = (kHighestPitch - pitch) * kRowH;
            const bool isBlack = black[pitch % 12];

            g.setColour (isBlack ? kKeyBlack : kKeyWhite);
            g.fillRect (2, y + 1, kKeysW - 4, kRowH - 2);

            // FL's four modes: none, the root of each octave, every key, or the
            // white ones. Roots is the default because one letter per octave is
            // enough to find your place, where every row labelled is a wall of
            // text at 14px - the other three exist for people who want them.
            const bool wantLabel = labelMode == 2
                                    || (labelMode == 1 && pitch % 12 == 0)
                                    || (labelMode == 3 && ! isBlack);
            if (wantLabel)
            {
                g.setColour (isBlack ? kKeyLabel : juce::Colours::black.withAlpha (0.7f));
                g.setFont (osui::valueFont (9.0f));
                g.drawText (PianoRollPage::noteName (pitch),
                            juce::Rectangle<int> (4, y, kKeysW - 8, kRowH),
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
        const int ph = proc_.transportPlaying() ? playheadX() : -1;

        for (int i = 0; i < pat.count; ++i)
        {
            const auto& n = pat.notes[i];
            auto r = noteRect (n).reduced (1, 1).toFloat();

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
            if (names && r.getWidth() > 36.0f)
            {
                g.setColour (juce::Colours::white.withAlpha (0.72f));
                g.setFont (osui::valueFont (9.0f));
                g.drawText (PianoRollPage::noteName (n.pitch),
                            r.withTrimmedLeft (5.0f).toNearestInt(),
                            juce::Justification::centredLeft, false);
            }

            if (ph >= 0 && (float) ph >= r.getX() && (float) ph < r.getRight())
            {
                g.setColour (juce::Colours::white.withAlpha (0.85f));
                g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
            }
        }
    }

    inline void PianoRollPage::Grid::mouseDown (const juce::MouseEvent& e)
    {
        // Pan first, before anything reads a cell: FL pans on the middle button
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
                                           kHighestPitch - (e.y / kRowH));
            drag_ = Drag::audition;
            audition (auditionPitch_, true);
            return;
        }

        int step = 0, pitch = 0;
        if (! cellAt (e.getPosition(), step, pitch))
        {
            drag_ = Drag::none;
            return;
        }

        auto& pat = proc_.notePattern();
        const int at = pat.indexOf (step, pitch);

        if (at >= 0)
        {
            const auto r = noteRect (pat.notes[at]);
            const int grip = juce::jmax (5, cellW_ / 4);

            // Shift+drag on the body of a note copies it: the copy follows the
            // pointer and the original stays put, which is how a phrase gets
            // built without redrawing every note. The length grip still wins
            // when the press lands on it, so a long note can always be
            // lengthened - which is the one thing the clone would shadow.
            if (e.mods.isShiftDown() && e.x < r.getRight() - grip)
            {
                cloneStep_ = -1;             // nothing is placed yet; the drag is
                clonePitch_ = -1;
                cloneVel_ = pat.notes[at].velocity;
                cloneLen_ = pat.notes[at].length;
                drag_ = Drag::clone;
                return;
            }

            // The right-hand fifth of a note is its length grip; anywhere else
            // is the body, and a click on the body removes the note.
            if (e.x >= r.getRight() - grip)
            {
                drag_ = Drag::resize;
                dragIndex_ = at;
                return;
            }
            pat.removeAt (step, pitch);
            drag_ = Drag::erase;
            owner_.pushEdit();
            return;
        }

        // Right-click on empty space does nothing; left places a note.
        if (e.mods.isPopupMenu())
        {
            drag_ = Drag::none;
            return;
        }

        errasynth::Note n;
        n.step = step;
        n.pitch = pitch;
        n.velocity = 0.8f;
        n.length = 1;
        pat.place (n);
        // Shift draws the length in the same gesture (FL's Shift+draw); a plain
        // left press starts a paint stroke instead.
        drag_ = e.mods.isShiftDown() ? Drag::draw : Drag::paint;
        drawStep_ = step;
        drawPitch_ = pitch;
        owner_.pushEdit();
    }

    inline void PianoRollPage::Grid::mouseDrag (const juce::MouseEvent& e)
    {
        auto& pat = proc_.notePattern();

        // Sliding up and down the gutter plays it the way a keyboard does: the
        // note left behind stops as the new one starts, so only one is held.
        if (drag_ == Drag::audition)
        {
            const int p = juce::jlimit (kLowestPitch, kHighestPitch,
                                        kHighestPitch - (e.y / kRowH));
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

        // Shift+draw: the note placed at mouse-down grows to the cell under the
        // pointer. Tracked by cell, so it survives the list re-sorting.
        if (drag_ == Drag::draw)
        {
            int step = 0, pitch = 0;
            if (! cellAt (e.getPosition(), step, pitch))
                return;
            const int at = pat.indexOf (drawStep_, drawPitch_);
            if (at >= 0)
            {
                pat.notes[at].length = juce::jlimit (1, errasynth::NotePattern::kMaxSteps,
                                                     step - drawStep_ + 1);
                owner_.pushEdit();
            }
            return;
        }

        // Shift+clone: one copy follows the pointer. It moves by being deleted
        // where it was and placed again, which is also what keeps it monophonic -
        // dragging it over a note replaces that note, exactly as painting does.
        if (drag_ == Drag::clone)
        {
            int step = 0, pitch = 0;
            if (! cellAt (e.getPosition(), step, pitch))
                return;
            if (step == cloneStep_ && pitch == clonePitch_)
                return;
            if (cloneStep_ >= 0)
                pat.removeAt (cloneStep_, clonePitch_);
            errasynth::Note n;
            n.step = step;
            n.pitch = pitch;
            n.velocity = cloneVel_;
            n.length = cloneLen_;
            if (pat.place (n))
            {
                cloneStep_ = step;
                clonePitch_ = pitch;
            }
            owner_.pushEdit();
            return;
        }

        if (drag_ == Drag::resize && dragIndex_ >= 0 && dragIndex_ < pat.count)
        {
            int step = 0, pitch = 0;
            if (cellAt (e.getPosition(), step, pitch))
                pat.notes[dragIndex_].length = juce::jlimit (1, errasynth::NotePattern::kMaxSteps,
                                                             step - pat.notes[dragIndex_].step + 1);
            owner_.pushEdit();
            return;
        }

        if (drag_ != Drag::paint && drag_ != Drag::erase)
            return;

        int step = 0, pitch = 0;
        if (! cellAt (e.getPosition(), step, pitch))
            return;

        const int at = pat.indexOf (step, pitch);

        if (drag_ == Drag::paint && at < 0)
        {
            errasynth::Note n;
            n.step = step;
            n.pitch = pitch;
            n.velocity = 0.8f;
            n.length = 1;
            if (pat.place (n))
                owner_.pushEdit();
        }
        else if (drag_ == Drag::erase && at >= 0)
        {
            pat.removeAt (step, pitch);
            owner_.pushEdit();
        }
    }

    inline void PianoRollPage::Grid::mouseUp (const juce::MouseEvent&)
    {
        // Whatever the gutter was holding is released here - including the case
        // where the drag ended outside the component, which JUCE still routes
        // back to the component the press started on.
        if (auditionPitch_ >= 0)
        {
            audition (auditionPitch_, false);
            auditionPitch_ = -1;
        }
        drag_ = Drag::none;
        dragIndex_ = -1;
        cloneStep_ = clonePitch_ = -1;
        drawStep_  = drawPitch_  = -1;
    }

    inline void PianoRollPage::Grid::mouseWheelMove (const juce::MouseEvent& e,
                                                     const juce::MouseWheelDetails& wheel)
    {
        // Alt+wheel over a note is FL's velocity gesture: the pointer is already
        // on the note being changed, and the wheel is the one control that can
        // set a per-note number without a second lane in the layout.
        if (e.mods.isAltDown())
        {
            int step = 0, pitch = 0;
            auto& pat = proc_.notePattern();
            if (cellAt (e.getPosition(), step, pitch))
            {
                const int at = pat.indexOf (step, pitch);
                if (at >= 0)
                {
                    const float d = wheel.deltaY > 0.0f ? 0.05f : -0.05f;
                    pat.notes[at].velocity = juce::jlimit (0.0f, 1.0f, pat.notes[at].velocity + d);
                    owner_.pushEdit();
                    return;
                }
            }
        }

        // Everything else is the viewport's scroll. The base class hands an
        // unhandled wheel up to the nearest enabled ancestor, and the Viewport
        // is exactly that - so this is the documented route rather than a way of
        // swallowing the event.
        juce::Component::mouseWheelMove (e, wheel);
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
            int step = 0, pitch = 0;
            const auto& pat = proc_.notePattern();
            if (cellAt (e.getPosition(), step, pitch))
            {
                const int at = pat.indexOf (step, pitch);
                if (at >= 0
                    && e.x >= noteRect (pat.notes[at]).getRight()
                                   - juce::jmax (5, cellW_ / 4))
                    cursor = juce::MouseCursor::LeftRightResizeCursor;
            }
        }

        setMouseCursor (cursor);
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
        // A click that never became a drag still deserves an answer: write the
        // file and say where it is.
        if (! dragged_)
            owner_.exportMidiAndReport();
        dragged_ = false;
    }

    // ---- the settings sheet ---------------------------------------------------

    // The rows, in order. `kind` picks how a row is drawn and changed: a group
    // heading, a switch, or one of the two cycling values. Kept out here rather
    // than inside the component because the page is what knows how to change
    // each one, and one table is what makes the two agree.
    namespace
    {
        enum SheetRowKind { sheetHeading = 0, sheetSwitch = 1, sheetContrast = 2, sheetKeyLabels = 3 };

        struct RollSheetRow { int kind; int arg; const char* label; };

        const RollSheetRow kRollSheetRows[] =
        {
            { sheetHeading,   0,                              "note display" },
            { sheetSwitch,    UiSettings::rollShadowBit,      "shadow" },
            { sheetSwitch,    UiSettings::rollRoundedBit,     "rounded corners" },
            { sheetSwitch,    UiSettings::rollNoteNamesBit,   "note names" },
            { sheetSwitch,    UiSettings::rollVelocityBit,    "velocity shading" },
            { sheetHeading,   0,                              "grid" },
            { sheetSwitch,    UiSettings::rollBlackRowsBit,   "shade black rows" },
            { sheetSwitch,    UiSettings::rollBeatShadingBit, "bar and beat lines" },
            { sheetSwitch,    UiSettings::rollInvertGridBit,  "invert the shading" },
            { sheetContrast,  0,                              "grid contrast" },
            { sheetHeading,   0,                              "keyboard" },
            { sheetKeyLabels, 0,                              "key labels" },
            { sheetHeading,   0,                              "view" },
            { sheetSwitch,    UiSettings::rollFollowBit,      "follow the playhead" },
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
            if (row.kind == sheetSwitch)
            {
                on = s.rollFlag ((UiSettings::RollFlag) row.arg);
                value = on ? "on" : "off";
            }
            else if (row.kind == sheetContrast)
            {
                value = PianoRollPage::contrastName (s.rollContrast());
            }
            else
            {
                value = PianoRollPage::keyLabelName (s.rollKeyLabels());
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
            case sheetContrast:   s.setRollContrast  ((s.rollContrast()  + 1) % 3); break;
            case sheetKeyLabels:  s.setRollKeyLabels ((s.rollKeyLabels() + 1) % 4); break;
            default:              return;      // a heading is a label, not a control
        }

        repaint();
        owner_.repaint();          // every switch here is a branch in the page's paint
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
        auto dir = ErraSynthAudioProcessor::generatedAudioDir();
        if (! dir.isDirectory() && dir.createDirectory().failed())
        {
            whyNot = "could not create " + dir.getFullPathName();
            return {};
        }

        // The writer and the name both live in NoteSequencer.h, so this page and
        // the port's `pattern export` produce the same file for the same edit.
        const juce::File out = errasynth::patternMidiFile (dir);
        if (! errasynth::writePatternMidi (proc_.notePattern(), out, whyNot))
            return {};
        return out;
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

        hint_.setText ("dragging " + out.getFileName(), juce::dontSendNotification);

        // The native drag, owned by the OS from here on - the same call the
        // sample editor and the REC page use (Visualisers.h:5409).
        juce::DragAndDropContainer::performExternalDragDropOfFiles (
            { out.getFullPathName() }, false, &chip_);
    }

    inline void PianoRollPage::exportMidiAndReport()
    {
        juce::String whyNot;
        const juce::File out = writeMidiFile (whyNot);

        if (! out.existsAsFile())
        {
            hint_.setText ("nothing to export: " + whyNot, juce::dontSendNotification);
            return;
        }

        hint_.setText ("written: " + out.getFullPathName(), juce::dontSendNotification);
    }
}
