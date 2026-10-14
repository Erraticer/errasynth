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

            enum class Drag { none, paint, erase, resize, audition };
            Drag drag_ = Drag::none;
            int  dragIndex_ = -1;
            int  auditionPitch_ = -1;   // the gutter key being held, or -1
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

        // ---- page internals --------------------------------------------------
        void pushEdit();                       // store + publish + repaint
        void applyCellWidth();                 // derive the step width and re-lay the grid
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

        ErraSynthAudioProcessor& proc_;

        juce::Viewport viewport_;
        std::unique_ptr<Grid> grid_;
        MidiChip chip_;

        juce::TextButton len8_  { "8" };
        juce::TextButton len16_ { "16" };
        juce::TextButton len32_ { "32" };
        juce::TextButton sw0_   { "0%" };
        juce::TextButton sw25_  { "25%" };
        juce::TextButton sw50_  { "50%" };
        juce::TextButton sw75_  { "75%" };
        juce::TextButton clear_ { "CLEAR" };
        juce::TextButton play_  { "PLAY" };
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
        : proc_ (p), chip_ (*this)
    {
        // The grid scrolls both ways: pitches down (always more than fit), steps
        // across (not at 32 steps in this width, but the Viewport is what keeps
        // that true if the pattern ceiling ever grows).
        viewport_.setScrollBarsShown (true, true);
        viewport_.setScrollBarThickness (10);
        grid_ = std::make_unique<Grid> (*this, proc_);
        viewport_.setViewedComponent (grid_.get(), false);
        addAndMakeVisible (viewport_);

        for (auto* b : { &len8_, &len16_, &len32_, &sw0_, &sw25_, &sw50_, &sw75_, &clear_, &play_ })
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

        addAndMakeVisible (chip_);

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
        for (auto* b : { &len8_, &len16_, &len32_, &sw0_, &sw25_, &sw50_, &sw75_, &clear_, &play_ })
            dress (*b, false);
        updateButtons();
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

        // The export chip is pinned right, and the readout takes what is left -
        // the chip is the one thing that must not be squeezed below its label.
        chip_.setBounds (b.removeFromRight (kChipW).reduced (0, 2));
        b.removeFromRight (osui::metrics::kGapGroup);
        readout_.setBounds (b.removeFromTop (b.getHeight() / 2));
        hint_.setBounds (b);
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
            // Repaint only the playhead's column - this timer runs at 30 Hz and
            // the grid is 1792px tall.
            const int x = grid_->playheadX();
            if (x != lastPlayX_)
            {
                if (lastPlayX_ >= 0)
                    grid_->repaint (lastPlayX_ - 1, 0, 3, grid_->getHeight());
                grid_->repaint (x - 1, 0, 3, grid_->getHeight());
                lastPlayX_ = x;
            }
        }
        else if (lastPlayX_ >= 0)
        {
            grid_->repaint (lastPlayX_ - 1, 0, 3, grid_->getHeight());
            lastPlayX_ = -1;
        }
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

        g.fillAll (kPlotBg);

        // Black-key rows are shaded, which is the whole of what makes a grid of
        // squares read as a keyboard. Derived from the pitch, not from a table
        // of row indices, so it stays right at every octave.
        static const bool black[12] = { false, true, false, true, false, false, true, false, true, false, true, false };
        for (int pitch = kLowestPitch; pitch <= kHighestPitch; ++pitch)
        {
            if (! black[pitch % 12])
                continue;
            const int y = (kHighestPitch - pitch) * kRowH;
            g.setColour (juce::Colours::black.withAlpha (0.10f));
            g.fillRect (kKeysW, y, steps * cellW_, kRowH);
        }

        // Row lines.
        g.setColour (kBody.withAlpha (0.18f));
        for (int pitch = kLowestPitch; pitch <= kHighestPitch + 1; ++pitch)
        {
            const int y = (kHighestPitch - pitch) * kRowH;
            g.fillRect (kKeysW, y, steps * cellW_, 1);
        }

        // Column lines: every step faint, every beat (four steps) solid, so the
        // bar structure is visible without counting.
        for (int s = 0; s <= steps; ++s)
        {
            const int x = kKeysW + s * cellW_;
            const bool beat = (s % errasynth::NotePattern::kStepsPerBeat) == 0;
            g.setColour (kBody.withAlpha (beat ? 0.42f : 0.16f));
            g.fillRect (x, 0, 1, getHeight());
        }
    }

    inline void PianoRollPage::Grid::paintKeys (juce::Graphics& g)
    {
        g.setColour (kFieldBgDeep);
        g.fillRect (0, 0, kKeysW, getHeight());

        static const bool black[12] = { false, true, false, true, false, false, true, false, true, false, true, false };
        static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

        for (int pitch = kLowestPitch; pitch <= kHighestPitch; ++pitch)
        {
            const int y = (kHighestPitch - pitch) * kRowH;
            const bool isBlack = black[pitch % 12];

            g.setColour (isBlack ? kKeyBlack : kKeyWhite);
            g.fillRect (2, y + 1, kKeysW - 4, kRowH - 2);

            // Only C is labelled: one letter per octave is enough to find your
            // place, and every row labelled is a wall of text at 14px.
            if (pitch % 12 == 0)
            {
                g.setColour (isBlack ? kKeyLabel : juce::Colours::black.withAlpha (0.7f));
                g.setFont (osui::valueFont (9.0f));
                juce::String label (names[pitch % 12]);
                label << (pitch / 12 - 1);            // MIDI 60 = C4
                g.drawText (label, juce::Rectangle<int> (4, y, kKeysW - 8, kRowH),
                            juce::Justification::centredRight, false);
            }
        }
    }

    inline void PianoRollPage::Grid::paintNotes (juce::Graphics& g)
    {
        const auto& pat = proc_.notePattern();
        for (int i = 0; i < pat.count; ++i)
        {
            const auto& n = pat.notes[i];
            auto r = noteRect (n).reduced (1, 1).toFloat();

            g.setColour (kAccentOsc.base);
            g.fillRoundedRectangle (r, 2.0f);

            // Velocity as brightness: a full-velocity note is the accent, a
            // quiet one reads dimmer. It is the only way the number is visible
            // without a second lane, and it costs one alpha.
            g.setColour (juce::Colours::white.withAlpha (0.15f + 0.35f * n.velocity));
            g.fillRoundedRectangle (r.withHeight (r.getHeight() * 0.42f), 2.0f);
        }
    }

    inline void PianoRollPage::Grid::mouseDown (const juce::MouseEvent& e)
    {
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
            // The right-hand fifth of a note is its length grip; anywhere else
            // is the body, and a click on the body removes the note.
            const auto r = noteRect (pat.notes[at]);
            if (e.x >= r.getRight() - juce::jmax (5, cellW_ / 4))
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

        // Right-click on empty space does nothing; left places a note and
        // starts a paint stroke.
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
        drag_ = Drag::paint;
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
