#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <cstdint>
#include <functional>

#include "../NotePattern.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"

// ============================================================================
//  PianoRollParts.h — the piano roll's standalone pieces.
//
//  Everything here is either a table or a component that talks to nobody. The
//  page owns the pattern, the selection and the drag in progress; these are the
//  parts that can be written down without knowing any of that:
//
//    - the scale table and the chord table, which are just music;
//    - noteNameOf, the one author for how a pitch is spelled;
//    - Ruler, the bar/beat strip above the grid. It is told what to draw
//      (setMetrics) rather than reaching back at the page, so the scrolling,
//      the zoom and the grid's own geometry stay the page's business;
//    - NoteInspector, the box a double-click opens. It reads and writes through
//      the three std::function hooks the page installs, so it never learns what
//      a NotePattern is.
//
//  Header-only on purpose: no new translation unit, so no CMake edit and no
//  reconfigure - the same reason the rest of the UI is built this way.
// ============================================================================
namespace osui::roll
{
    // ---- spelling ----------------------------------------------------------
    inline const char* const kPitchNames[12] =
        { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    // MIDI 60 is C4, the convention FL and most DAWs use.
    inline juce::String noteNameOf (int pitch)
    {
        const int pc = ((pitch % 12) + 12) % 12;
        juce::String s (kPitchNames[pc]);
        s << (pitch / 12 - 1);
        return s;
    }

    // ---- scales ------------------------------------------------------------
    //  A scale is a 12-bit mask, bit i set when the note i semitones above the
    //  root is in it. Masks rather than interval lists because the two things
    //  the editor does with a scale - "is this pitch in it" and "shade the rows
    //  that are" - are both a single bit test, and a mask cannot get out of step
    //  with itself the way a list plus a count can.
    struct ScaleType
    {
        const char*  name;
        std::uint16_t mask;
    };

    // ---- toolbar glyphs ------------------------------------------------------
    //  Hand-drawn paths, because this interface has no icon font - it is Cascadia
    //  Mono and Microsoft YaHei, and the geometric shapes a fallback font would
    //  give are neither the same shape nor the same size on two machines. Each
    //  glyph is authored in a 16x16 box and scaled to whatever the button hands
    //  it, so one definition serves every DPI - and the colour comes from the
    //  caller, so a lit button lights its icon with the colour it lights its
    //  text with.
    //
    //  Every shape is rectangles and circles on purpose. A magnet drawn as a real
    //  horseshoe needs an arc whose sweep direction depends on how a reader
    //  pictures the angle convention, and at twenty pixels nobody can tell a
    //  wrong sweep from a right one until they see it - so the magnet here is
    //  three bars, which cannot come out inside out.
    enum class Glyph { none, grid, snap, stamp, scale, sliders, dots };

    inline void paintGlyph (juce::Graphics& g, Glyph which,
                            juce::Rectangle<float> area, juce::Colour colour)
    {
        if (which == Glyph::none || area.getWidth() < 4.0f || area.getHeight() < 4.0f)
            return;

        // Square, centred, then scaled - so a wide icon area and a tall one put
        // the same glyph in the same shape rather than stretching it.
        const float side = juce::jmin (area.getWidth(), area.getHeight()) * 0.78f;
        const auto box = juce::Rectangle<float> (side, side).withCentre (area.getCentre());

        g.saveState();
        g.addTransform (juce::AffineTransform::scale (side / 16.0f)
                            .translated (box.getX(), box.getY()));
        g.setColour (colour);

        switch (which)
        {
            case Glyph::grid:
                g.fillRect (1.5f, 1.5f, 5.5f, 5.5f);
                g.fillRect (9.0f, 1.5f, 5.5f, 5.5f);
                g.fillRect (1.5f, 9.0f, 5.5f, 5.5f);
                g.fillRect (9.0f, 9.0f, 5.5f, 5.5f);
                break;

            case Glyph::snap:
                // A horseshoe: two poles and the bridge between their feet.
                g.fillRect (3.0f, 2.5f, 3.4f, 11.0f);
                g.fillRect (9.6f, 2.5f, 3.4f, 11.0f);
                g.fillRect (3.0f, 9.0f, 10.0f, 4.5f);
                break;

            case Glyph::stamp:
                // A chord, drawn as the stack it is: root widest, then up.
                g.fillRect (2.0f, 3.5f, 12.0f, 3.0f);
                g.fillRect (4.2f, 7.0f,  7.6f, 3.0f);
                g.fillRect (6.4f, 10.5f, 3.2f, 3.0f);
                break;

            case Glyph::scale:
                g.drawRect (1.5f, 4.5f, 13.0f, 7.5f, 1.4f);
                g.fillRect (4.3f, 4.5f, 2.5f, 4.4f);
                g.fillRect (9.2f, 4.5f, 2.5f, 4.4f);
                break;

            case Glyph::sliders:
                g.fillRect (2.0f, 4.7f, 12.0f, 1.7f);
                g.fillRect (2.0f, 9.6f, 12.0f, 1.7f);
                g.fillEllipse (8.6f, 3.3f, 4.4f, 4.4f);
                g.fillEllipse (3.0f, 8.2f, 4.4f, 4.4f);
                break;

            case Glyph::dots:
                g.fillEllipse (3.0f, 6.5f, 3.0f, 3.0f);
                g.fillEllipse (6.5f, 6.5f, 3.0f, 3.0f);
                g.fillEllipse (10.0f, 6.5f, 3.0f, 3.0f);
                break;

            case Glyph::none:
            default:
                break;
        }

        g.restoreState();
    }

    inline const ScaleType kScaleTypes[] =
    {
        { "off",              0xFFFu },   // 0: no shading, no snapping
        { "chromatic",        0xFFFu },
        { "major",            0x0AB5u },
        { "natural minor",    0x05ADu },
        { "harmonic minor",   0x09ADu },
        { "melodic minor",    0x0AADu },
        { "dorian",           0x06ADu },
        { "phrygian",         0x05ABu },
        { "lydian",           0x0AD5u },
        { "mixolydian",       0x06B5u },
        { "locrian",          0x056Bu },
        { "major pentatonic", 0x0295u },
        { "minor pentatonic", 0x04A9u },
        { "blues",            0x04E9u },
    };

    constexpr int kScaleCount = (int) (sizeof (kScaleTypes) / sizeof (kScaleTypes[0]));
    static_assert (kScaleCount == 14, "the sheet cycles these by index; keep the count honest");

    // The short form, for the same reason the chords have one: "SCALE maj pent"
    // fits a toolbar button where "SCALE major pentatonic" does not. Index-
    // aligned with kScaleTypes, guarded by the assert below.
    inline const char* const kScaleSymbols[] =
    {
        "off", "chrom", "maj", "min", "harm min", "mel min", "dor", "phr",
        "lyd", "mix", "loc", "maj pent", "min pent", "blues",
    };

    static_assert ((int) (sizeof (kScaleSymbols) / sizeof (kScaleSymbols[0])) == kScaleCount,
                   "kScaleSymbols must stay index-aligned with kScaleTypes");


    inline bool scaleIsOff (int type) noexcept
    {
        return type <= 0 || type >= kScaleCount ? false : (kScaleTypes[type].mask == 0xFFFu);
    }

    // The root is 0..11 (C..B), an index into kPitchNames.
    inline bool pitchInScale (int pitch, int root, int type) noexcept
    {
        if (type <= 0 || type >= kScaleCount)
            return true;
        const std::uint16_t mask = kScaleTypes[type].mask;
        if (mask == 0xFFFu)
            return true;
        const int pc = ((pitch - root) % 12 + 12) % 12;
        return (mask & (1u << pc)) != 0;
    }

    // The nearest in-scale pitch, searching outwards so a pitch already in the
    // scale never moves. Ties go up, which is the direction a player's hand
    // expects when a scale is imposed on a note that sits between two of its
    // degrees.
    inline int snapPitchToScale (int pitch, int root, int type) noexcept
    {
        if (type <= 0 || type >= kScaleCount || kScaleTypes[type].mask == 0xFFFu)
            return pitch;

        for (int d = 0; d <= 6; ++d)
        {
            if (d == 0)
            {
                if (pitchInScale (pitch, root, type))
                    return pitch;
                continue;
            }
            if (pitch + d <= 127 && pitchInScale (pitch + d, root, type))
                return pitch + d;
            if (pitch - d >= 0 && pitchInScale (pitch - d, root, type))
                return pitch - d;
        }
        return pitch;
    }

    // Which key the pattern is in, worked out the way a person would: count the
    // pitch classes it uses and take the scale that explains the most of them.
    // Ties go to the earlier entry in the table, which is why major and the
    // common modes come first - a wrong answer is worse than a plain one.
    //
    // `found` is false when there is nothing to go on, so the caller can leave
    // the current scale alone rather than being handed a guess.
    struct ScaleGuess { int root = 0; int type = 2; bool found = false; };

    template <typename Pattern>
    inline ScaleGuess detectScale (const Pattern& pat, int minNotes = 3)
    {
        ScaleGuess g;
        if (pat.count < minNotes)
            return g;

        int hist[12] = { 0 };
        for (int i = 0; i < pat.count; ++i)
            hist[((pat.notes[i].pitch % 12) + 12) % 12] += 1;

        int bestScore = -1;
        for (int type = 2; type < kScaleCount; ++type)              // chromatic explains nothing
        {
            for (int root = 0; root < 12; ++root)
            {
                int score = 0;
                for (int pc = 0; pc < 12; ++pc)
                {
                    const int rel = ((pc - root) % 12 + 12) % 12;
                    if ((kScaleTypes[type].mask & (1u << rel)) != 0)
                        score += hist[pc];
                }
                if (score > bestScore)
                {
                    bestScore = score;
                    g.root = root;
                    g.type = type;
                    g.found = true;
                }
            }
        }

        // A scale that only covers what a pentatonic would is not a diagnosis;
        // require it to account for nearly every note that was played.
        int total = 0;
        for (int pc = 0; pc < 12; ++pc)
            total += hist[pc];
        if (bestScore < total - (total / 8))
            g.found = false;

        return g;
    }

    // ---- chords ------------------------------------------------------------
    //  A stamp is a root plus offsets in semitones, written as intervals from
    //  the root. Five voices is the ceiling: past that a stamp stops being a
    //  chord and starts being a voicing, which is a different feature.
    struct ChordType
    {
        const char* name;
        int count;
        int intervals[5];
    };

    inline const ChordType kChordTypes[] =
    {
        { "off",          0, { 0 } },
        { "major",        3, { 0, 4, 7 } },
        { "minor",        3, { 0, 3, 7 } },
        { "diminished",   3, { 0, 3, 6 } },
        { "augmented",    3, { 0, 4, 8 } },
        { "sus2",         3, { 0, 2, 7 } },
        { "sus4",         3, { 0, 5, 7 } },
        { "power",        2, { 0, 7 } },
        { "major 6th",    4, { 0, 4, 7, 9 } },
        { "minor 6th",    4, { 0, 3, 7, 9 } },
        { "dominant 7th", 4, { 0, 4, 7, 10 } },
        { "major 7th",    4, { 0, 4, 7, 11 } },
        { "minor 7th",    4, { 0, 3, 7, 10 } },
        { "half dim 7th", 4, { 0, 3, 6, 10 } },
        { "diminished 7", 4, { 0, 3, 6, 9 } },
        { "add9",         4, { 0, 4, 7, 14 } },
        { "minor add9",   4, { 0, 3, 7, 14 } },
        { "dominant 9",   5, { 0, 4, 7, 10, 14 } },
        { "minor 9",      5, { 0, 3, 7, 10, 14 } },
        { "major 9",      5, { 0, 4, 7, 11, 14 } },
    };

    constexpr int kChordCount = (int) (sizeof (kChordTypes) / sizeof (kChordTypes[0]));

    // The short form of each name, for a toolbar button that has to say both
    // what it is and what it is set to inside 120 pixels - "STAMP min add9",
    // where the full name would be "STAMP minor add9" and would not fit beside
    // the other three. Index-aligned with the table above and sitting next to
    // it, with the static_assert below to make a drift a build error rather
    // than a wrong label.
    inline const char* const kChordSymbols[] =
    {
        "-", "maj", "min", "dim", "aug", "sus2", "sus4", "5",
        "maj6", "min6", "7", "maj7", "min7", "m7b5", "dim7",
        "add9", "min add9", "9", "min9", "maj9",
    };

    static_assert ((int) (sizeof (kChordSymbols) / sizeof (kChordSymbols[0])) == kChordCount,
                   "kChordSymbols must stay index-aligned with kChordTypes");

    // Nineteen chords in one list is a menu nobody reads to the end, so the
    // stamp menu shows three families and puts the chords behind them. Which
    // family a chord belongs to is one number per row of the table above,
    // index-aligned the same way - so adding a chord means giving it a family
    // here, and the assert below catches the case where that is forgotten.
    inline const char* const kChordFamilyNames[] =
    {
        "triads", "sevenths", "extended",
    };

    constexpr int kChordFamilyCount = (int) (sizeof (kChordFamilyNames)
                                             / sizeof (kChordFamilyNames[0]));

    inline const int kChordFamilyOf[] =
    {
        0,   // off            (never listed; index 0 is "single note")
        0, 0, 0, 0, 0, 0, 0,      // major minor diminished augmented sus2 sus4 power
        1, 1, 1, 1, 1, 1, 1,      // the two 6ths, then the five 7ths
        2, 2, 2, 2, 2,            // add9, minor add9, then the three 9ths
    };

    static_assert ((int) (sizeof (kChordFamilyOf) / sizeof (kChordFamilyOf[0])) == kChordCount,
                   "kChordFamilyOf must stay index-aligned with kChordTypes");

    // Writes the chord rooted at `pitch` starting at `startTicks`, one note per
    // interval, into the pattern. Voices past MIDI 127 are dropped rather than
    // folded down an octave: a folded voice is a different chord, and silently
    // playing one would be worse than the top of a chord being missing.
    //
    // Returns how many were placed, so the caller can say "the chord did not
    // fit" instead of leaving the user to count.
    inline int stampChord (errasynth::NotePattern& pat,
                           int chordIndex, int startTicks, int pitch,
                           int lengthTicks, float velocity)
    {
        if (chordIndex <= 0 || chordIndex >= kChordCount)
            return 0;

        const ChordType& c = kChordTypes[chordIndex];
        int placed = 0;
        for (int v = 0; v < c.count; ++v)
        {
            const int p = pitch + c.intervals[v];
            if (p > 127 || p < 0)
                continue;
            errasynth::Note n;
            n.start    = startTicks;
            n.pitch    = p;
            n.length   = lengthTicks;
            n.velocity = velocity;
            if (pat.place (n))
                ++placed;
        }
        return placed;
    }

    // ---- the time ruler ----------------------------------------------------
    //  The bar/beat strip above the grid. It is told where the grid is and how
    //  wide a step is; it never asks. That is what keeps the horizontal scroll
    //  honest: the page pushes the viewport's x into it, so the numbers and the
    //  grid can only ever be one number apart.
    class Ruler : public juce::Component
    {
    public:
        Ruler() { setInterceptsMouseClicks (true, false); }

        // A click (or a drag) on the ruler puts the playhead at that tick. Only
        // the standalone has a playhead to put - with a host the transport is
        // the host's - so the page decides whether to act on this at all; the
        // ruler just reports where it was hit.
        std::function<void (int tick)> onLocate;

        void mouseDown (const juce::MouseEvent& e) override { hit (e); }
        void mouseDrag (const juce::MouseEvent& e) override { hit (e); }

        // Called by the page whenever any of these move: a resize, a zoom, a
        // scroll, an edit that changed the pattern length.
        void setMetrics (int keysW, int cellW, int ticksPerStep,
                         int lengthTicks, int beatsPerBar, int offsetX)
        {
            if (keysW == keysW_ && cellW == cellW_ && ticksPerStep == ticksPerStep_
                && lengthTicks == lengthTicks_ && beatsPerBar == beatsPerBar_
                && offsetX == offsetX_)
                return;
            keysW_ = keysW;  cellW_ = cellW;  ticksPerStep_ = ticksPerStep;
            lengthTicks_ = lengthTicks;  beatsPerBar_ = beatsPerBar;  offsetX_ = offsetX;
            repaint();
        }

        int tickAtX (int x) const noexcept
        {
            if (cellW_ <= 0 || ticksPerStep_ <= 0)
                return 0;
            const int rx = x + offsetX_ - keysW_;
            const double t = (double) rx * (double) ticksPerStep_ / (double) cellW_;
            return juce::jmax (0, juce::roundToInt (t));
        }

        void paint (juce::Graphics& g) override;

    private:
        void hit (const juce::MouseEvent& e)
        {
            if (onLocate)
                onLocate (tickAtX (e.x));
        }

        int keysW_ = 46, cellW_ = 24, ticksPerStep_ = 24, lengthTicks_ = 384;
        int beatsPerBar_ = 4, offsetX_ = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Ruler)
    };

    inline void Ruler::paint (juce::Graphics& g)
    {
        const auto bounds = getLocalBounds();
        g.fillAll (kFieldBgDeep);

        const int barTicks = ticksPerStep_ * 4 * beatsPerBar_;
        if (barTicks <= 0 || cellW_ <= 0)
            return;

        const double pxPerTick = (double) cellW_ / (double) ticksPerStep_;

        // Bars first, then beats, then the sixteenths - widest first, so a
        // narrow zoom simply never draws the finer ones instead of drawing them
        // on top of each other into a smear.
        const int stepTicks = ticksPerStep_;
        const int beatTicks = ticksPerStep_ * 4;

        for (int t = 0; t <= lengthTicks_; t += stepTicks)
        {
            const int x = keysW_ + (int) std::lround ((double) t * pxPerTick) - offsetX_;
            if (x < -40 || x > bounds.getWidth() + 40)
                continue;

            const bool isBar  = (t % barTicks) == 0;
            const bool isBeat = (t % beatTicks) == 0;

            float a = 0.10f;                       // a sixteenth
            int   h = 4;
            if (isBeat) { a = 0.30f; h = 8; }
            if (isBar)  { a = 0.55f; h = 14; }

            g.setColour (kBody.withAlpha (a));
            g.fillRect (x, bounds.getBottom() - h, 1, h);

            if (isBar)
            {
                // The number is the bar, counted from one - a ruler that started
                // at zero would be correct and unreadable.
                g.setColour (kHeadingText);
                g.setFont (osui::valueFont (9.5f));
                g.drawText (juce::String (t / barTicks + 1),
                            juce::Rectangle<int> (x + 3, 1, 34, bounds.getHeight() - 6),
                            juce::Justification::centredLeft, false);
            }
        }

        g.setColour (kBody.withAlpha (0.35f));
        g.fillRect (0, bounds.getBottom() - 1, bounds.getWidth(), 1);
    }

    // ---- the note inspector -------------------------------------------------
    //  What a double-click on a note opens: the four numbers a note has, each
    //  editable, plus delete. It reads and writes through the three hooks the
    //  page installs, so it holds no reference to the pattern and cannot edit
    //  one behind the page's back.
    //
    //  Positions are shown in *steps* and stored in ticks. The grid is a step
    //  grid and "4.5" is a thing a person can aim at; "108" is not, and asking
    //  anyone to divide by 24 in their head to place a note would be a worse
    //  editor dressed up as a more precise one. The tick value is on the caption
    //  line, so the model stays visible where it matters.
    class NoteInspector : public juce::Component
    {
    public:
        struct Target
        {
            int   start    = 0;      // ticks
            int   pitch    = 60;
            int   length   = 24;     // ticks
            float velocity = 0.8f;
            bool  valid    = false;  // false = nothing selected; the box hides
        };

        std::function<Target()>            read;     // page -> here
        std::function<void (const Target&)> write;   // here -> page (may move the note)
        std::function<void()>              erase;
        std::function<void()>              close;

        static constexpr int kW = 208;
        static constexpr int kH = 138;

        NoteInspector();

        void setTarget (const Target& t);
        void paint (juce::Graphics& g) override;
        void resized() override;

    private:
        void pushEdit();          // parse the four fields and hand them over

        juce::Label      title_;
        juce::Label      startLabel_, lenLabel_, pitchLabel_, velLabel_;
        juce::Label      start_, len_, pitch_, vel_;
        juce::TextButton del_ { "DELETE" };
        juce::TextButton done_ { "CLOSE" };

        bool updating_ = false;   // guards the setText -> onTextChange -> write loop
        int  ticksPerStep_ = 24;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NoteInspector)
    };

    inline NoteInspector::NoteInspector()
    {
        auto field = [this] (juce::Label& caption, juce::Label& value, const char* text)
        {
            caption.setText (text, juce::dontSendNotification);
            caption.setFont (osui::valueFont (9.5f));
            caption.setJustificationType (juce::Justification::centredLeft);
            caption.setColour (juce::Label::textColourId, kOffText);
            addAndMakeVisible (caption);

            value.setEditable (true, true, false);
            value.setFont (osui::valueFont (11.5f));
            value.setJustificationType (juce::Justification::centredLeft);
            value.setColour (juce::Label::textColourId, kHeadingText);
            value.setColour (juce::Label::textWhenEditingColourId, kHeadingText);
            value.setColour (juce::Label::backgroundColourId, kFieldBgDeep);
            value.setColour (juce::Label::outlineColourId, kBody.withAlpha (0.5f));
            value.onTextChange = [this] { pushEdit(); };
            addAndMakeVisible (value);
        };

        title_.setFont (osui::valueFont (10.0f));
        title_.setColour (juce::Label::textColourId, kOffText);
        addAndMakeVisible (title_);

        field (startLabel_, start_, "start (step)");
        field (lenLabel_,   len_,   "length (step)");
        field (pitchLabel_, pitch_, "pitch");
        field (velLabel_,   vel_,   "velocity");

        for (auto* b : { &del_, &done_ })
        {
            b->setColour (juce::TextButton::buttonColourId, kWidgetBg.withAlpha (0.9f));
            b->setColour (juce::TextButton::textColourOffId, kOffText);
            b->setWantsKeyboardFocus (false);
            addAndMakeVisible (*b);
        }

        del_.onClick = [this] { if (erase) erase(); };
        done_.onClick = [this] { if (close) close(); };
    }

    inline void NoteInspector::setTarget (const Target& t)
    {
        updating_ = true;

        const double steps = (double) ticksPerStep_;
        title_.setText (t.valid ? "note " + noteNameOf (t.pitch) + "  |  "
                                      + juce::String (t.start) + " tick  |  24 tick = 1 step"
                                : "no note",
                        juce::dontSendNotification);

        start_.setText (juce::String (t.start / steps, 3), juce::dontSendNotification);
        len_.setText   (juce::String (t.length / steps, 3), juce::dontSendNotification);
        pitch_.setText (juce::String (t.pitch), juce::dontSendNotification);
        vel_.setText   (juce::String (t.velocity, 3), juce::dontSendNotification);

        updating_ = false;
    }

    inline void NoteInspector::pushEdit()
    {
        if (updating_ || ! write)
            return;

        Target t;
        t.start    = juce::roundToInt (start_.getText().getDoubleValue() * ticksPerStep_);
        t.length   = juce::roundToInt (len_.getText().getDoubleValue()   * ticksPerStep_);
        t.pitch    = juce::roundToInt (pitch_.getText().getDoubleValue());
        t.velocity = (float) vel_.getText().getDoubleValue();
        t.valid    = true;

        if (t.start  < 0)     t.start  = 0;
        if (t.length < 1)     t.length = 1;
        if (t.pitch  < 0)     t.pitch  = 0;
        if (t.pitch  > 127)   t.pitch  = 127;
        if (t.velocity < 0.0f) t.velocity = 0.0f;
        if (t.velocity > 1.0f) t.velocity = 1.0f;

        write (t);
    }

    inline void NoteInspector::paint (juce::Graphics& g)
    {
        neu::inset (g, getLocalBounds().toFloat().reduced (0.5f), 5.0f, kWidgetBg, 0.92f);
        g.setColour (kBody.withAlpha (0.4f));
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 5.0f, 0.5f);
    }

    inline void NoteInspector::resized()
    {
        auto r = getLocalBounds().reduced (8, 6);
        title_.setBounds (r.removeFromTop (14));
        r.removeFromTop (4);

        auto row = [&r] (juce::Label& caption, juce::Label& value)
        {
            auto line = r.removeFromTop (22);
            caption.setBounds (line.removeFromLeft (78));
            value.setBounds (line);
            r.removeFromTop (3);
        };

        row (startLabel_, start_);
        row (lenLabel_,   len_);
        row (pitchLabel_, pitch_);
        row (velLabel_,   vel_);

        r.removeFromTop (2);
        auto buttons = r.removeFromTop (20);
        done_.setBounds (buttons.removeFromRight (58));
        buttons.removeFromRight (5);
        del_.setBounds (buttons.removeFromRight (70));
    }
}
