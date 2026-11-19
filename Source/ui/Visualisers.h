#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "ControlCells.h"
#include "ModDrag.h"
#include "Menu.h"                   // osui::menu::show/showAt: one way to open a menu
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "futils.h"
#include "memory.h"                 // vital::StereoMemory: the engine's audio history
#include "fourier_transform.h"      // vital::FFT<>: same transform WaveFrame uses
#include "line_generator.h"
#include "wavetable.h"
#include "wavetable_creator.h"       // saveWavetableToLibrary: creator->stateToJson()
#include "file_source.h"            // FileSource::kWaveBlend: the resynthesis fade
#include "sample_source.h"
#include "sound_engine.h"           // getStatusOutput: the audio-rate readouts
#include "json/json.h"              // the nlohmann json vendored with vital
#include "FxpVitalConverter.h"      // fxp2vital::wavetableToJson: .wav -> engine JSON
#include "SapiSpeech.h"             // O-3: the system voice, behind a no-JUCE seam
#include "SampleEdit.h"             // the sample editor's model: trim, fades, level, bake
#include "../WavetableImport.h"    // oswt::applyAudioFile: shared with MATCH's BUILD
#include "../WavetableFileFormat.h" // errawt:: : the .errawt envelope around a saved table

// ============================================================================
//  Engine views.
//
//  Pictures of engine state rather than lists of controls: the wavetable
//  waveform, an envelope's shape, an LFO's shape. All three read the engine
//  directly and are SyncCells, so the editor's poll refreshes them the same way
//  it refreshes a knob - nothing extra to wire, and a preset load or an edit
//  from outside redraws them for free.
//
//  Two deliberate choices:
//
//    - WaveView follows Serum and Vital in letting you drag the waveform to
//      move the wavetable frame. It writes through setControlValue(), the same
//      single write path everything else uses.
//    - EnvCurveView shapes its segments with vital::futils::powerScale, the
//      engine's own curve function, so the drawing cannot drift away from what
//      the envelope actually does.
// ============================================================================
namespace osui
{
    // Escape hatch for bisecting engine-read crashes: setting ERRA_SYNTH_NO_VIEWS
    // makes the editor skip every header view, so engine-only faults can be told
    // apart from ones the views provoke. Read once, at first use.
    inline bool viewsDisabled()
    {
        static const bool disabled =
            juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_NO_VIEWS", "").isNotEmpty();
        return disabled;
    }

    // Used by the preset-load trace in PluginProcessor to say which thread a load
    // ran on - a crash there leaves no other evidence behind.
    inline juce::String threadLabel()
    {
        auto* thread = juce::Thread::getCurrentThread();
        return thread != nullptr ? thread->getThreadName() : juce::String ("non-juce thread");
    }

    // The time cursor: the band that sweeps a curve or a waveform while the
    // engine plays. Vital's real-time displays live or die by this marker -
    // without it a picture of a modulator is a poster, with it the picture is
    // the modulator. `x` is already in local coordinates; a value outside the
    // plot means "nothing playing", which draws nothing.
    //
    // It is a band rather than the hairline it used to be, because of what now
    // sits underneath it: a 1px line over a shadow is invisible at the moment
    // the shadow is brightest, which is exactly the moment the playhead matters.
    // Three nested strips and a bright core is the same structure the shadow
    // itself is built from, so the two read as one object.
    inline void drawTimeCursor (juce::Graphics& g, juce::Rectangle<float> r, float x,
                                ostheme::ThemeColour accent)
    {
        if (x < r.getX() || x > r.getRight() || r.getWidth() < 4.0f)
            return;

        // Outermost first, so the halo is a halo and not a cover.
        g.setColour (accent.withAlpha (0.10f));
        g.fillRect (x - 5.5f, r.getY(), 11.0f, r.getHeight());
        g.setColour (accent.withAlpha (0.22f));
        g.fillRect (x - 2.5f, r.getY(), 5.0f, r.getHeight());

        // The bright core on top is what the eye tracks. Painted as a rectangle
        // rather than a line: `x` is fractional, and drawVerticalLine takes an
        // int, which would quantise a slow playhead into visible steps.
        g.setColour (juce::Colours::white.withAlpha (0.80f));
        g.fillRect (x - 0.5f, r.getY() + 0.5f, 1.0f, r.getHeight() - 1.0f);
    }

    // ---- the sweep shadow --------------------------------------------------
    //
    //  What the time cursor leaves behind it. Every column loses a little of
    //  itself each tick, and the columns the playhead crossed since the last
    //  tick are set back to full - the same mechanism, and the same two numbers,
    //  as the sample page's own trail (SampleView::advanceTrail, which took them
    //  from vital's SampleViewer). Two displays that animate the last second of
    //  playback should not be able to disagree about how fast a trail goes cold.
    //
    //  The columns are the plot's width divided evenly and are deliberately not
    //  a property of the shape drawn over them: a shadow is about time, so it
    //  must not care whether what sits underneath is an envelope, a triangle or
    //  a random walk. That is also why this is a class of its own rather than a
    //  term in each view's drawPlot.
    class SweepTrail
    {
    public:
        // `phase` is a fraction of the plot's width, or negative for "nothing
        // playing" - the same convention drawTimeCursor uses, so a view can hand
        // both the same number. Returns true when the picture changed, which is
        // the caller's cue to repaint: the trail keeps moving on ticks where the
        // shape has not.
        //
        // `restartSerial` is optional and negative means "this view has no such
        // readout". A modulator that retriggers resets its phase on every note,
        // and from the phase alone that is a drop indistinguishable from a cycle
        // that wrapped. The two are not the same picture: a wrap swept from the
        // old position to the end and from the start to the new one, a retrigger
        // swept nothing, because the stretch in between was never played. Passing
        // the engine's note serial (ErraSynthAudioProcessor::lfoPhaseNote) lets
        // this tell them apart instead of lighting a whole plot on every note.
        bool advance (float phase, int restartSerial = -1)
        {
            if ((int) boost_.size() != kColumns)
                boost_.assign ((size_t) kColumns, 0.0f);

            const bool playing = phase >= 0.0f;

            const bool restarted = playing && restartSerial >= 0
                                    && restartSerial != restartSerial_;
            if (restartSerial >= 0)
                restartSerial_ = restartSerial;

            // A fresh note: the playhead reappears wherever the modulator starts,
            // and the stretch between the old position and the new one was never
            // played. Snap to it rather than light it up - and a retrigger while
            // something is already sounding is the same event, only without the
            // gap that would have set wasPlaying_ false first.
            if (playing && (! wasPlaying_ || restarted))
                from_ = phase;
            wasPlaying_ = playing;

            bool changed = false;

            if (playing)
            {
                const float delta = std::abs (phase - from_);

                // A phase that has stopped is not a phase that has finished, and
                // 1.0 - 0 * anything is 1.0: without this an envelope parked on
                // its sustain holds the whole shadow at full brightness for as
                // long as the note is held, which is the thing a trail is not
                // allowed to do. A stationary playhead cools at the base rate,
                // and lights nothing - there is no swept stretch to show, and the
                // playhead itself is drawTimeCursor's job, not this one's. Every
                // moving phase takes exactly the path it always did.
                const bool moved = delta > 0.0f;
                const float decay = moved
                        ? juce::jlimit (kDecay, 1.0f, 1.0f - delta * kSpeedDecayMult)
                        : kDecay;
                for (auto& b : boost_)
                    b *= decay;

                if (moved)
                {
                    const int a = columnFor (from_);
                    const int b = columnFor (phase);
                    if (b >= a)
                    {
                        for (int i = a; i <= b; ++i)
                            boost_[(size_t) i] = 1.0f;
                    }
                    else
                    {
                        // The shape wrapped under the playhead - an LFO's cycle does
                        // this once per period, and an envelope's release does it
                        // once. The tail belongs to both ends of the picture, not to
                        // the whole stretch between them, which was never played.
                        //
                        // Only when it really ran off the end, though: a phase that
                        // merely fell is a restart whose serial this view could not
                        // read (an envelope has no note serial next to its stage,
                        // only a VoiceState), and there is nothing swept to show
                        // for it. Lighting both ends for a restart is what turned a
                        // fast run of notes into a plot that flashed end to end.
                        if (from_ >= kWrapFromMin && phase < kWrapPhaseMax)
                        {
                            for (int i = a; i < kColumns; ++i)
                                boost_[(size_t) i] = 1.0f;
                            for (int i = 0; i <= b; ++i)
                                boost_[(size_t) i] = 1.0f;
                        }
                    }
                }

                from_ = phase;
                changed = true;
            }
            else
            {
                // Nothing sounding. Let the tail die rather than freeze it: a
                // frozen highlight claims the modulator is still running.
                for (auto& b : boost_)
                {
                    if (b <= 0.0f)
                        continue;
                    b = (b * kDecay < kFloor) ? 0.0f : b * kDecay;
                    changed = true;
                }
            }

            return changed;
        }

        // ---- what a test can read ------------------------------------------
        //  A shadow is not a value, so the only honest readouts are "how much of
        //  the plot is lit" and "is anything driving it". Both are published on
        //  the trace by the views, because a picture that changed says nothing
        //  about why - and "the trail is lit" is the whole claim this class makes.
        int litColumns() const
        {
            int n = 0;
            for (float b : boost_)
                if (b > kLitFloor)
                    ++n;
            return n;
        }

        bool live() const { return wasPlaying_; }
        float lastPhase() const { return from_; }

        // Painted under the curve, never over it: the shadow is a fact about the
        // last fraction of a second, and the shape it lies on is the thing being
        // edited.
        void paint (juce::Graphics& g, juce::Rectangle<float> r,
                    ostheme::ThemeColour accent) const
        {
            if ((int) boost_.size() != kColumns || r.getWidth() < 8.0f)
                return;

            const float cell = r.getWidth() / (float) kColumns;
            for (int i = 0; i < kColumns; ++i)
            {
                const float amount = boost_[(size_t) i];
                if (amount <= 0.01f)
                    continue;

                // Brighter, not merely tinted, which is the statement the sample
                // page's trail makes too: the lit part of the picture is the part
                // that has been played. ThemeColour carries brighter() itself,
                // for the same reason it carries withAlpha() - a resolved copy
                // would be a copy of the table as it was when it was made.
                g.setColour (accent.brighter (0.55f).withAlpha (kMaxAlpha * amount));

                // The half-pixel of overlap is for the seams: adjacent columns
                // rounded to the same edge leave a hairline where the shadow is
                // brightest, and that hairline reads as a grid line nobody drew.
                g.fillRect (r.getX() + cell * (float) i, r.getY(),
                            cell + 0.5f, r.getHeight());
            }
        }

    private:
        static int columnFor (float phase)
        {
            return juce::jlimit (0, kColumns - 1,
                                 (int) (phase * (float) kColumns));
        }

        // Vital's SampleViewer numbers, by way of SampleView::advanceTrail.
        static constexpr int kColumns = 48;
        static constexpr float kDecay = 0.9f;
        static constexpr float kSpeedDecayMult = 5.0f;
        static constexpr float kFloor = 0.02f;

        //  What a genuine wrap looks like from the two positions either side of
        //  it: the old one at the far end of the plot and the new one at the near
        //  end. Anything less lopsided than that did not cross the boundary in
        //  one tick, so it is a jump and not a sweep. Half the plot each way is
        //  generous - a tick that advances the phase by more than half a cycle
        //  means an LFO running above 30Hz at 60fps, where the trail is a motion
        //  blur anyway.
        static constexpr float kWrapFromMin = 0.5f;
        static constexpr float kWrapPhaseMax = 0.5f;

        // A wash, not a fill: this sits under a curve that is being read, and a
        // shadow strong enough to be the subject would be a second curve.
        //
        // Measured rather than guessed, because "too subtle to see" and "not
        // drawn at all" look the same from the source: at 0.20 a fully lit column
        // came out 10 luma steps from the plot's own background (237 -> 227 on
        // this skin), which is below what reads as a shadow at 3px wide. 0.45 is
        // where the ramp is legible end to end without the darkest part of it
        // competing with the curve drawn over it.
        static constexpr float kMaxAlpha = 0.45f;
        static constexpr float kLitFloor = 0.01f;   // below paint()'s own cutoff

        std::vector<float> boost_;
        float from_ = 0.0f;
        bool wasPlaying_ = false;
        int restartSerial_ = -1;     // the last note serial a caller handed in
    };

    // ---- the two parameters a picture's axes mean --------------------------
    //
    //  Declared up here rather than beside the gesture that uses it, because
    //  EngineView describes its handles in these terms and EngineView comes
    //  first. The struct is pure data; the pulling lives with the pictures, at
    //  fxdrag::Pull.
    namespace fxdrag
    {
        //  Named rather than hard-coded because the same picture stands behind
        //  different pairs - F.FX writes a resonance, a delay's filter a spread -
        //  and neither name belongs in the code that draws a curve. An empty
        //  name means that axis does not exist: the distortion's plot is the
        //  wave, so neither of its two sides is a parameter.
        struct Axes
        {
            std::string across;
            std::string down;
        };
    }

    // SettableTooltipClient is what provides setTooltip() - a bare Component
    // has no tooltip support of its own.
    class EngineView : public juce::Component,
                       public SyncCell,
                       public moddrag::ModDropTarget,
                       public juce::SettableTooltipClient
    {
    public:
        EngineView (ErraSynthAudioProcessor& p, Accent accent)
            //  An empty destination on purpose: a picture only becomes a
            //  modulation target for the handle the hand is on, and that is
            //  set by noteDown. Wiring the picture to one of its parameters up
            //  front would make the whole rectangle a target for a parameter
            //  whose handle is at one corner of it.
            :               moddrag::ModDropTarget (p, *this, std::string(), accent.base),
              proc_ (p), accent_ (accent)
        {
            // The plot layer, not a region: an EngineView is an EngineView wherever it
            // is put down, so it carries its own tag and wins over whatever region
            // it happens to sit in. That is what makes `sections.plots` reach the
            // dock's envelope tiles and the sample editor with one word.
            ostheme::tagSection (*this, ostheme::SectionId::plots);
            setInterceptsMouseClicks (false, false);
        }

        void resized() override
        {
            plot_ = getLocalBounds().toFloat().reduced (3.0f);
            if (captionVisible_ && caption_.isNotEmpty())
                plot_.removeFromTop (kCaptionH);

            // Now that plot_ is real. A view whose handles sit at fractions of
            // the plot has nothing to do until this has run once.
            rebuildGrabs();
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            auto full = getLocalBounds().toFloat().reduced (0.5f);

            if (! plateVisible_)
            {
                //  The caller owns the surface (see setPlateVisible). Nothing is
                //  drawn here at all - not even a border, because the pane the
                //  caller draws is the border.
            }
            else if (neu::on())
            {
                // Every plot in the editor goes through this one function - the
                // four oscillator pictures, both envelope curves, the LFO editor,
                // the sample editor, every filter and Fx response, and both
                // analysis scopes - so this is the highest-leverage line of the
                // whole skin. A plate becomes a groove, because a plate here is
                // something you look *into*: it is the one surface in the
                // reference that is recessed rather than raised, and making it
                // the only recessed thing is what keeps a page of raised cards
                // from reading as one flat sheet of plastic.
                //
                // `insetBehind` rather than `inset`, because this one call site
                // has to work inside a raised card (the dock tiles) and on the
                // page (the sample and take editors) and there is no single fill
                // that is the surface in both. The groove's own shading is the
                // whole of what it has to say, so it draws that and no floor.
                neu::insetBehind (g, full, 4.0f, 0.6f);
            }
            else
            {
                g.setColour (osui::kTextBg);
                g.fillRoundedRectangle (full, 4.0f);
                g.setColour (osui::kBody.withAlpha (0.55f));
                g.drawRoundedRectangle (full, 4.0f, 1.0f);
            }

            // A subclass may park a strip of its own (WaveView's selector bar)
            // above the caption line; the caption follows below it.
            if (topInset_ > 0)
                full.removeFromTop ((float) topInset_);

            if (captionVisible_ && caption_.isNotEmpty())
            {
                //  See setCaptionMuted: this view's title is already written in
                //  the name bar above, so the caption is a note about the audio
                //  rather than the name of the panel - plain and grey, and the
                //  name bar stays the loudest thing on the picture.
                //
                //  0.62 was the first value and it read as a disabled row:
                //  measured on the light skin, that line's darkest pixel came
                //  out 212.0 luma on a 235.7 field - a 23.7-step delta, where
                //  the bold form it replaces had 91. 0.85 measures 202.4, or
                //  33.3 steps: still plainly under the name bar, and no longer
                //  a line that has to be hunted for. The ceiling on this lift is
                //  low - kBody is itself a light grey - which is the reason the
                //  fix is a lift and not a different colour.
                g.setColour (captionMuted_ ? osui::kBody.withAlpha (0.85f)
                                           : accent_.base.withAlpha (0.9f));
                g.setFont (osui::uifont::font (osui::metrics::kFontTiny, ((int) (captionMuted_ ? juce::Font::plain
                                                            : juce::Font::bold) != 0)));
                g.drawText (caption_, full.removeFromTop (kCaptionH).reduced (5.0f, 0.0f),
                            juce::Justification::centredLeft, false);
            }

            drawPlot (g, plot_);
        }

        // A picture that can be pulled overrides this; the ones that are
        // readouts leave it alone. Interception is the whole switch - this class
        // starts with mouse clicks off - so a view that does not override it
        // cannot be dragged at all, which is what the merged FILTER column and
        // every dock tile rely on.
        //
        // The body lives here rather than in each of the nine because the three
        // things it does - take the clicks, restore the pointer, rebuild the
        // handles - are the same three everywhere. A view that overrides it is
        // adding a tooltip, and calls back up.
        virtual void setEditable (bool on)
        {
            if (on == editable_)
                return;

            editable_ = on;
            setInterceptsMouseClicks (on, false);
            setMouseCursor (juce::MouseCursor::NormalCursor);
            rebuildGrabs();
            repaint();
        }

        bool editable() const noexcept { return editable_; }

        // ---- what a picture offers to the hand ------------------------------
        //
        //  A handle is a point on the picture and the pair of parameters that
        //  point stands for. Listing them here, rather than solving the geometry
        //  again inside each view's mouse code, is what makes the three gestures
        //  one gesture on all nine pictures: a right click on a handle opens
        //  that parameter's modulation menu, a double click puts it back, and a
        //  drag that did not start on a handle moves nothing at all.
        //
        //  The last clause is the one that was wrong before this existed. The
        //  drag used to be the whole rectangle - `travel` only asked whether the
        //  left button was down - so pressing empty space beside a curve and
        //  pulling sideways moved a cutoff. On a 686px picture that is most of
        //  the picture, and it reads as the page having a mind of its own.
        //
        //  `reset` is the parameter a double click restores. Usually `across`,
        //  but not always: the reverb's three handles each own a different
        //  parameter and none of them is an axis, so each one names its own.
        struct Grab
        {
            juce::Point<float> at;
            fxdrag::Axes axes;
            std::string reset;
            juce::String what;      // the parameter's own spelling, for traces
        };

        // Rebuilt by whichever view knows where its handles go, after the plot
        // has been laid out and after its values have moved.
        void setGrabs (std::vector<Grab> g)
        {
            const size_t before = grabs_.size();
            grabs_ = std::move (g);

            if (hover_ >= (int) grabs_.size())
                hover_ = -1;

            //  The count and the positions, never the values: a test asks
            //  "does this picture have a handle, and is it on the picture", and a
            //  log line per poll of the ten numbers would bury both.
            if (moddrag::traceEnabled() && grabs_.size() != before)
            {
                juce::String line ("fxgrab     " + juce::String ((int) grabs_.size())
                                   + " handles  plot " + plot_.toString());
                for (const auto& h : grabs_)
                    line += "  [" + h.what + " " + juce::String (h.at.x, 0)
                          + "," + juce::String (h.at.y, 0) + "]";
                moddrag::trace (line);
            }
        }

        const std::vector<Grab>& grabs() const { return grabs_; }
        int grabCount() const { return (int) grabs_.size(); }

        // Twelve pixels, not "the nearest one anywhere": a hand that lands a
        // third of the way along a curve is aiming at the picture, not at a dot
        // at the far end of it, and a grab radius that reaches across the plot
        // is the old whole-rectangle behaviour wearing a dot.
        static constexpr float kGrabRadius = 12.0f;

        //  Virtual for the pictures whose handle is a *line* rather than a dot:
        //  the distortion's drive is a rail up the centre of the picture, and a
        //  12px circle around the puck would make a 109px control grabbable on
        //  24 of its pixels. Everything else keeps this answer.
        virtual int grabAt (juce::Point<float> p) const
        {
            int best = -1;
            float bestD = kGrabRadius;
            for (int i = 0; i < (int) grabs_.size(); ++i)
            {
                const float d = grabs_[(size_t) i].at.getDistanceFrom (p);
                if (d <= bestD)
                {
                    bestD = d;
                    best = i;
                }
            }
            return best;
        }

        //  A drag out of the LFO panel lands on a *name*, and ModDropTarget
        //  carries exactly one - EngineView passes an empty string, because a
        //  picture with several handles has no single answer. Nothing overrode
        //  this, so every picture on the page refused every drag: an effect
        //  whose parameters the engine happily accepts modulation on read as one
        //  that takes none, and a screenshot cannot tell the two apart.
        //
        //  Answered from grabAt rather than from a table, because grabAt is
        //  already each view's own geometry. A picture that overrides it (the
        //  distortion's rail and strip, anything that turns on grabsAnywhere)
        //  then gets the right answer without a line of its own here.
        std::string destinationAt (juce::Point<int> pos) const override
        {
            //  The card's copy of a picture is a map of the pedal, not a
            //  control: nothing on it should light up as a drop target.
            if (! editable_)
                return {};

            const int h = grabAt (pos.toFloat());
            if (h < 0 || h >= (int) grabs_.size())
                return {};

            return grabs()[(size_t) h].reset;
        }

        int grabbed() const noexcept { return grabbed_; }
        int hovered() const noexcept { return hover_; }        // A view dropped into a dock tile brings its title with it, and a tile is
        // about 120px wide - the caption would be an ellipsis over the curve. The
        // tile draws its own name instead, so the view's is turned off. Default
        // on: every other home for a view has the room for it.
        void setCaptionVisible (bool on)
        {
            if (on == captionVisible_)
                return;
            captionVisible_ = on;
            resized();
            repaint();
        }

        // Whether the caption is a heading or a note. The accent-and-bold form is
        // what makes a line read as a heading, and it is right wherever the line
        // is the only place a name is written. In the sample editor it is not:
        // the name bar above spells the sample out in its own plate, and the
        // caption directly under it repeated the same word in the loudest type
        // on the panel. Muted, the caption keeps what the name bar does not say
        // - the length and the rate - and stops competing for the first glance.
        //
        // Set by the view rather than by the skin, so that every other EngineView
        // keeps the loud form it has always had.
        void setCaptionMuted (bool on)
        {
            if (on == captionMuted_)
                return;
            captionMuted_ = on;
            repaint();
        }

        //  Whether the picture draws a plate of its own.
        //
        //  Every picture in the editor sits on a card, and a plate is what
        //  separates it from the card. The two analysis views in the mascot
        //  window do not: they sit on the wallpaper, and a plate there is a slab
        //  of a colour that belongs to the synth, with the desktop showing
        //  around it - measured on the reference wallpaper, kPageBg at 0.55 over
        //  a dark red desktop came out a muddy brown, and the groove's two sets
        //  of offset strokes read as a 2px light frame around it. The window
        //  draws them a pane of glass instead (MascotBody::drawGlassPane) and
        //  turns their own plate off, which is the whole of this switch.
        void setPlateVisible (bool on)
        {
            if (on == plateVisible_)
                return;
            plateVisible_ = on;
            repaint();
        }

    protected:
        virtual void drawPlot (juce::Graphics&, juce::Rectangle<float> area) = 0;

        //  A note on the floor, because two attempts at this envelope got it
        //  wrong in opposite directions and both looked the same on screen.
        //
        //  The plate is the data area: it ends where the plot ends, with the
        //  plot's ordinary margin of 2.5px on all four sides - the same 2.5px
        //  every other picture here has. A scale drawn for a plot goes *inside*
        //  that rectangle (see EnvCurveView::drawGrid), never under it.
        //
        //  There used to be a hook here - plateBottomCut() - that let a view
        //  stop its plate short so a footer could hang below. It closed the gap
        //  inside the plate and opened a worse one outside it: the plate itself
        //  then ended eleven pixels above the LFO's next to it, so the dock's
        //  cards no longer stood on the same floor. In a row of cards, a shared
        //  floor is the thing the eye reads first.

        // Called once the plot rectangle has been settled, so a view can put its
        // handles where the drawing put its landmarks. Before this the plot is
        // 0x0 and every handle would land on the same corner.
        virtual void rebuildGrabs() {}

        // One handle moved by so much travel. The axes are the picture's own -
        // a cutoff across and a resonance up on one, a drive up on another - so
        // the view says what they are and the base class does the bookkeeping.
        // False when the parameter would not move, which is also the answer for
        // a picture that has handles but no gesture (the reverb's chorus is
        // drawn, not dragged).
        virtual bool moveGrab (int, juce::Point<int>) { return false; }

        // ---- the pointer, arriving and leaving ------------------------------
        void hoverAt (juce::Point<float> p)
        {
            const int h = grabAt (p);
            if (h == hover_)
                return;

            hover_ = h;
            setMouseCursor (h >= 0 ? juce::MouseCursor::DraggingHandCursor
                                   : juce::MouseCursor::NormalCursor);

            // On the dot, name the parameter - the picture's own tooltip says
            // what the curve is, and this says which of its numbers is under the
            // hand, which is the question a dot raises. Between dots the
            // picture's own line comes back.
            if (h >= 0 && grabs_[(size_t) h].what.isNotEmpty())
            {
                juce::String tip = "Drag to move " + grabs_[(size_t) h].what
                                 + " - double-click to reset";
                const juce::String extra = handleTip (h);
                if (extra.isNotEmpty())
                    tip += ", " + extra;
                setTooltip (tip);
            }
            else
                setTooltip (idleTip_);

            repaint();
        }

        void clearHover()
        {
            if (hover_ < 0)
                return;
            hover_ = -1;
            setMouseCursor (juce::MouseCursor::NormalCursor);
            setTooltip (idleTip_);
            repaint();
        }

        // A press: remember which handle, and answer the right button here so
        // that nine pictures cannot answer it nine ways. False means there was
        // no handle under the hand, and a drag that false reached moves nothing.
        bool noteDown (const juce::MouseEvent& e)
        {
            last_ = e.getPosition();
            pressPos_ = last_;
            grabbed_ = grabAt (e.position.toFloat());

            //  A new press is a new gesture: the dead bands start over, or the
            //  second drag on the same picture would inherit the first one's
            //  arming and answer from its first pixel.
            axisArmed_[0] = axisArmed_[1] = false;
            axisSlack_[0] = axisSlack_[1] = 0;

            //  Which handle a press found, and how many existed to find. A
            //  probe that presses the wrong place and a view that has no
            //  handles at all look identical from the outside - both do
            //  nothing - and telling them apart cost an hour of guessing at
            //  coordinates once. This line is that difference.
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("grabdown  at " + e.getPosition().toString()
                                + "  hit " + juce::String (grabbed_)
                                + "  of " + juce::String ((int) grabs_.size()));

            if (e.mods.isPopupMenu())
            {
                if (grabbed_ >= 0)
                    openModulationMenu (grabbed_);
                grabbed_ = -1;
                return false;
            }

            //  A picture that says "press anywhere" takes the nearest handle
            //  when the hand missed: 12px of a 962px picture is a target a hand
            //  misses more often than it hits, and a press that does nothing is
            //  indistinguishable from a picture that cannot be dragged. The
            //  right button is excluded - that one opens a menu on the handle
            //  the hand actually named, not on the nearest one.
            if (grabbed_ < 0 && grabsAnywhere() && ! grabs_.empty())
                grabbed_ = nearestGrab (e.position.toFloat());

            return grabbed_ >= 0;
        }

        void noteUp()
        {
            grabbed_ = -1;
            lockAxis_ = 0;
            axisArmed_[0] = axisArmed_[1] = false;
            axisSlack_[0] = axisSlack_[1] = 0;
        }

        //  Whether a press anywhere counts as taking hold of the picture, rather
        //  than only a press on a handle. False by default: a picture whose
        //  handles are a set of separate landmarks (an equaliser's three bands)
        //  must not treat a press between them as a grab of the nearest one, and
        //  the eight unchanged views keep the behaviour they were tuned with.
        //
        //  The filter response turns it on because it has exactly one handle and
        //  no way to be sure you found it. See noteDown and mouseDrag for what
        //  else this switches on - the nearest handle, and the axis lock.
        virtual bool grabsAnywhere() const { return false; }

        //  Whether the gesture is held to one axis. True wherever a picture
        //  takes a press anywhere, which is where the lock was born; the F.FX
        //  pedal overrides it because its two axes are two things a hand means
        //  to move together (erra, 2026-11-18: "一次拉只能拉 x 或者 y 轴").
        virtual bool locksAxis() const { return grabsAnywhere(); }

        //  Whether holding shift holds the gesture to one axis, for a picture
        //  whose *default* is free. Off everywhere else: a picture that already
        //  locks has nothing to gain, and a picture that was built free has never
        //  answered a modifier.
        virtual bool shiftLocksAxis() const { return false; }

        //  How far the hand must travel on an axis before that axis is allowed
        //  to move anything, for a picture that is free on both. Zero by default.
        //
        //  It exists for the second axis of a picture whose second parameter is
        //  coarse: F.FX's resonance has 22px of travel in a 125px plot, so the
        //  few pixels of sag in a long sideways sweep are 6% of its range - the
        //  exact thing the old axis lock was protecting, paid for with a
        //  gesture that could not move both. A dead band protects the same thing
        //  while leaving the diagonal alone.
        virtual int axisDeadband (bool) const { return 0; }

        //  One axis' worth of this event, after its dead band. The held-back
        //  pixels are *spent* arming the axis rather than dropped, so the travel
        //  that does arrive is still one pixel for one - no jump when the axis
        //  wakes up, and no accumulation of a dead zone the hand never sees.
        int axisTravel (int axis, int step)
        {
            const int band = axisDeadband (axis == 1);
            if (band <= 0 || step == 0 || axisArmed_[axis])
                return step;

            axisSlack_[axis] += step;
            if (std::abs (axisSlack_[axis]) < band)
                return 0;

            axisArmed_[axis] = true;
            const int out = axisSlack_[axis] - (axisSlack_[axis] > 0 ? band : -band);
            axisSlack_[axis] = 0;
            return out;
        }

        //  The handle the hand is closest to, ignoring the hit radius. Only
        //  meaningful when grabsAnywhere() is true, and only correct with at
        //  least one handle.
        int nearestGrab (juce::Point<float> p) const
        {
            int best = -1;
            float bestDistance = std::numeric_limits<float>::max();

            for (int i = 0; i < (int) grabs_.size(); ++i)
            {
                const float d = grabs_[(size_t) i].at.getDistanceFrom (p);
                if (d < bestDistance)
                {
                    bestDistance = d;
                    best = i;
                }
            }
            return best;
        }

        bool resetGrabAt (juce::Point<float> p)
        {
            const int h = grabAt (p);
            return h >= 0 && resetGrab (h);
        }

        // The value a handle was born with. The same rule the dial beside the
        // picture already has (ControlCells.h, KnobCell), so "put it back" is
        // one gesture on this page rather than two.
        bool resetGrab (int h)
        {
            if (h < 0 || h >= (int) grabs_.size())
                return false;

            const std::string& name = grabs_[(size_t) h].reset;
            const auto* d = detailsFor (name);
            if (d == nullptr)
                return false;

            if (std::abs (d->default_value - engineRawValue (proc_, name)) <= 1.0e-5f)
                return false;

            proc_.setControlValue (name, (vital::mono_float) d->default_value);
            return true;
        }

        // "What is driving this" - the question the dial beside the picture can
        // already answer and the picture could not. The destination is set first
        // because ModDropTarget carries one name, and the hand has just said
        // which of the picture's several it means.
        void openModulationMenu (int h)
        {
            if (h < 0 || h >= (int) grabs_.size())
                return;

            openModulationMenuFor (grabs_[(size_t) h].reset);
        }

        // The same menu, named rather than indexed. The two pictures that keep
        // their own hitTest - the reverb's three uprights and the compressor's
        // twelve numbers - find their parameter their own way and come in here.
        void openModulationMenuFor (const std::string& name)
        {
            if (name.empty())
                return;

            setDestination (name);
            showMenu (this);
        }

        // The word the picture uses when the hand is not on a handle. Kept here
        // because hoverAt and clearHover have to put it back verbatim, and a
        // view that set its own tooltip directly would lose it on the first
        // hover.
        void setIdleTip (juce::String text)
        {
            idleTip_ = std::move (text);
            if (hover_ < 0)
                setTooltip (idleTip_);
        }

        // ---- the gesture, once ----------------------------------------------
        //
        //  Every picture on the FX page inherits these five. Before this each
        //  view wrote its own mouseDown/mouseDrag/mouseUp, and two of the nine
        //  had grown a double click on top - which is why only the reverb and
        //  the compressor could be reset, and only they answered a right click
        //  with anything.
        //
        //  A view that overrides one of these still owns the whole gesture for
        //  its picture (the reverb's three uprights are caught by their own
        //  hitTest), so nothing here is forced on a picture that has reasons of
        //  its own.
        void mouseDown (const juce::MouseEvent& e) override { noteDown (e); }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            // Left button only: JUCE reports a drag of any button here, and the
            // right one has just opened a menu.
            if (grabbed_ < 0 || ! e.mods.isLeftButtonDown())
                return;

            const auto pos = e.getPosition();
            const juce::Point<int> raw = pos - last_;
            last_ = pos;

            if (raw.isOrigin())
                return;

            //  The lock, when the picture asks for it: one axis at a time,
            //  decided by the first movement and held until the button comes
            //  up. The reason is measured rather than argued - a hand pulling a
            //  cutoff sideways always drifts a few pixels vertically, and with
            //  both axes live that drift quietly rewrote the second parameter on
            //  every sweep.
            //
            //  It is now a separate question from "does a press anywhere count"
            //  (see locksAxis), and a picture whose default is free can still be
            //  held to one axis by holding shift (see shiftLocksAxis). The
            //  pictures that always lock keep the behaviour they were tuned
            //  with.
            juce::Point<int> delta = raw;
            if (locksAxis() || (shiftLocksAxis() && e.mods.isShiftDown()))
            {
                //  The direction is decided from the *total* travel since the
                //  press, not from this event: the first event of a drag is one
                //  or two pixels long and its slope is noise, so a lock taken
                //  there picks the axis by coin flip. Below the threshold
                //  nothing moves, which costs the drag three pixels of its
                //  length and saves it from becoming a vertical drag because the
                //  hand was a pixel off.
                if (lockAxis_ == 0)
                {
                    const juce::Point<int> total = pos - pressPos_;
                    if (std::abs (total.x) + std::abs (total.y) < 3)
                        return;
                    lockAxis_ = std::abs (total.x) >= std::abs (total.y) ? 1 : 2;
                }

                if (lockAxis_ == 1)
                    delta.y = 0;
                else
                    delta.x = 0;
            }
            else
            {
                //  Free on both axes, with a dead band on any axis that asks for
                //  one - the compromise between "the hand may move both" and
                //  "a sagging sweep must not rewrite the coarse axis". See
                //  axisDeadband; the pixels held back are spent arming the axis,
                //  so the travel that does arrive is still one for one.
                delta.x = axisTravel (0, raw.x);
                delta.y = axisTravel (1, raw.y);
            }

            if (delta.isOrigin() || ! moveGrab (grabbed_, delta))
                return;

            //  Numbers first, then the handles. syncFromEngine early-returns when
            //  its own window of values has not moved, so the explicit
            //  rebuildGrabs after it is the belt to that braces: the dot is
            //  placed from values, and placing it from values that have not been
            //  read yet leaves it one drag behind the curve.
            syncFromEngine();
            rebuildGrabs();
        }

        void mouseUp (const juce::MouseEvent&) override { noteUp(); }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (resetGrabAt (e.position.toFloat()))
                syncFromEngine();
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            hoverAt (e.position.toFloat());
        }

        void mouseExit (const juce::MouseEvent&) override { clearHover(); }

        //  A third gesture, for the one parameter the two axes had no room for.
        //  On the EQ that is the band's Q: a bell's width is the shape of the
        //  curve, not a place on it, so there is no dot to put a hand on. While
        //  the picture is the whole band - no drawer open - the wheel is the
        //  only input left, and it is what lets the shut band still reach nine
        //  of the twelve parameters instead of six.
        //
        //  Returns whether the view wanted the notch, so a picture with nothing
        //  to scroll does not swallow one.
        virtual bool wheelGrab (int, int) { return false; }

        //  What the wheel does on this dot, for the tooltip. A picture whose
        //  handles carry exactly two parameters each has nothing to add here,
        //  and the other eight say nothing.
        virtual juce::String handleTip (int) { return {}; }

        void mouseWheelMove (const juce::MouseEvent& e,
                             const juce::MouseWheelDetails& w) override
        {
            if (! editable_)
                return;

            const int h = grabAt (e.position.toFloat());
            if (h < 0)
                return;

            //  One notch is one step whichever way the platform reports it: a
            //  trackpad's fractional deltas would otherwise make the step depend
            //  on how fast the hand moved.
            const int steps = w.deltaY > 0.0f ? 1 : (w.deltaY < 0.0f ? -1 : 0);
            if (steps != 0 && wheelGrab (h, steps))
                repaint();
        }

        void setCaption (juce::String text)
        {
            if (text == caption_)
                return;
            caption_ = std::move (text);
            repaint();
        }

        static constexpr float kCaptionH = 11.0f;

        ErraSynthAudioProcessor& proc_;
        Accent accent_;
        juce::Rectangle<float> plot_;
        juce::String caption_;
        bool captionVisible_ = true;
        bool captionMuted_ = false;
        bool plateVisible_ = true;   // false: the caller supplies the surface
        bool editable_ = false;
        int topInset_ = 0;

        // ---- the handles and the hand ---------------------------------------
        std::vector<Grab> grabs_;
        int grabbed_ = -1;      // the handle a drag is holding, or -1
        int hover_ = -1;        // the handle under the pointer, or -1
        int lockAxis_ = 0;      // 0 undecided, 1 across only, 2 up/down only
        bool axisArmed_[2] = { false, false };  // past its dead band this gesture
        int axisSlack_[2] = { 0, 0 };           // travel held back, per axis
        juce::Point<int> last_; // where the pointer was on the previous event
        juce::Point<int> pressPos_;  // ...and where it went down, for the axis lock
        juce::String idleTip_;  // the picture's own tooltip, put back on exit
    };

    // ---- writing a table into the library folder ---------------------------
    //
    //  Two callers do it: the picture's right click menu, and Vital's own
    //  editor's "Save As Wavetable" - which in this host has no FullInterface to
    //  hand the job to, so the editor asks us instead (O-1c). They share this
    //  rather than keep two copies because "never overwrite" is the rule that
    //  cannot be got wrong twice: there is no name field and no overwrite prompt
    //  here, so silently replacing a library entry is a way to lose work that
    //  cannot be undone. A collision takes the next free suffix instead, and both
    //  callers trace which one landed.
    //
    //  Returns the file that was written, or a default File() if nothing was.
    inline juce::File saveWavetableToLibrary (WavetableCreator* creator,
                                             const juce::String& tableName)
    {
        if (creator == nullptr)
            return {};

        // The library's own folder, because that is what the arrows, the name
        // menu and the browser all read: a table saved anywhere else would be
        // saved out of reach.
        //
        // The naming rule (never overwrite, take the next suffix) and the
        // .errawt envelope both live in errawt::writeTable - the control port
        // saves through the same function, and two copies of "never overwrite"
        // is exactly the kind of rule that gets fixed in one of them.
        return errawt::writeTable (ErraSynthAudioProcessor::erraSynthWavetablesDir(),
                                   tableName, creator->stateToJson());
    }

    // ---- the `< name >` strips' shared menu plumbing -----------------------
    //
    //  Every bar in this file opens the same kind of menu: a possibly long list
    //  anchored to the bar's name pill, chosen by 1-based item id, broken into a
    //  fresh column every kMenuColumnBreak entries so a folder of a hundred
    //  names does not run off the bottom of the screen.
    //
    //  What the three of them also share is the part that is easy to get wrong.
    //  showMenuAsync, not showMenu - the synchronous call throws the result away,
    //  so a click closes the menu and changes nothing. And the callback outlives
    //  the call that set it up: a view here lives and dies with the page it is
    //  on, so the result has to arrive through a SafePointer rather than through
    //  `this`, or a menu still open when its page is torn down writes into freed
    //  memory. Both of those were bugs once; neither should have to be
    //  rediscovered per bar.
    inline constexpr int kMenuColumnBreak = 30;

    // `owner` is the view the bar belongs to, and `onChosen` is handed that same
    // view rather than a captured `this` - so a caller cannot forget the guard,
    // because there is nothing to capture. `onChosen` is taken as a deduced
    // callable rather than a std::function: a lambda does not deduce to one, and
    // asking every caller to spell the type out is how a helper stops being
    // worth having.
    //
    // `anchor` is the pill, not the bar: a menu is left-aligned under its target
    // (juce_PopupMenu.cpp:856-882), and on a strip that is 300px wide the
    // difference between "under the name I clicked" and "under the strip" is
    // the difference between two clicks that look like they belong to different
    // features. The one caller that passes a view instead of a pill is the
    // view's own right-click menu, where the view *is* what was clicked.
    template <typename Owner, typename OnChosen>
    inline void showBarMenu (juce::Component& anchor, juce::PopupMenu menu, Owner* owner,
                             OnChosen onChosen)
    {
        juce::Component::SafePointer<Owner> safe (owner);
        //  From the anchor: a menu is its own window and would otherwise resolve
        //  the desktop LookAndFeel rather than this one. One call here covers
        //  every bar that opens a menu through this helper - see ui/Menu.h.
        osui::menu::show (menu, anchor, [safe, onChosen] (int result)
        {
            if (safe != nullptr && result > 0)
                onChosen (*safe, result);
        });
    }

    // The `< name >` strip along a WaveView's top edge. The arrows step through
    // the synth's own wavetable library in sorted order; the name opens a menu
    // grouped by the library's top-level folders. A separate component so its
    // hover states never tangle with the waveform's drag gesture underneath.
    class WavetableBar : public juce::Component
    {
    public:
        std::function<void()> onPrev, onNext, onBrowse;

        // ---- the whole strip as the module's lamp --------------------------
        //  On the oscillator page the bar shares a row with the module's name,
        //  and there the name chip, the enable dot and this pill were three
        //  boxes of one row saying one thing. In this mode the strip IS the
        //  row: it draws its own plate, the three zones draw nothing but their
        //  glyphs, and the plate's colour is the module's on/off state.
        //
        //  The click that used to land on the chip's dot now lands on the plate
        //  itself - anywhere the name zone does not cover. The name zone is
        //  shrunk to its own text in this mode so that the rest of the plate
        //  stays pressable; with the full-width zone it used to take, there was
        //  no plate left to press.
        std::function<void()> onToggleModule;

        void setWholeBar (bool on)
        {
            if (on == wholeBar_)
                return;
            wholeBar_ = on;
            resized();
            repaint();
        }

        void setModuleOn (bool on)
        {
            if (on == moduleOn_)
                return;
            moduleOn_ = on;
            repaint();
        }

        //  Show the state as a dot instead of as a plate colour. The plate form
        //  needs the whole strip; a column shares its strip with the name.
        void setModuleDotVisible (bool on)
        {
            if (on == moduleDot_)
                return;
            moduleDot_ = on;
            resized();
            repaint();
        }

        // The zone map's way in. It used to be a fourth bar button labelled
        // "Z", which nobody could read: a letter says nothing about key ranges,
        // and its tooltip only helped after a hover. It became a dot inlaid in
        // the name pill, which was worse - in the pill's corner it was both
        // tiny and sitting on the pill's own click. It is now a ZONES chip in
        // its own slot at the left end of the strip, and only on the page that
        // has zones (setZonesVisible, below).
        std::function<void()> onZones;

        // The zone list's way in: the [n/m] pill beside the name. Kept apart
        // from onZones rather than folded into it, because "show me the key
        // ranges" and "move me to another zone" are different questions and the
        // map answers only the first.
        std::function<void()> onZoneSlot;

        //  The sample editor's own two controls, and why they are in this strip
        //  rather than floating over the picture.
        //
        //  They were its top 24px - `kActionStrip`, a band reserved out of the
        //  plot - because a zero-length fade parks its grip at the picture's top
        //  corner, which is exactly where the reset glyph and the export
        //  crosshair sat. Two things the mouse can press in the same pixel is
        //  one of them being unreachable, and the strip was the arrangement
        //  where neither could happen; it cost the waveform 24px of height and
        //  put a single unexplained crosshair in a band of its own.
        //
        //  Moving both up here removes the contest at the source, and the 24px
        //  goes back to the waveform. Opt-in, and off by default, for the same
        //  reason the zone dot is: this strip is also the wavetable's list and
        //  the filter's model name, and neither of those has an edit to undo or
        //  a file to drag out.
        std::function<void()> onReset, onExportDrag;

        explicit WavetableBar (ostheme::ThemeColour accent) : accent_ (accent)
        {
            //  The zone map's way in, and the first thing on the strip.
            //
            //  It has now been four things, and the first three failed the same
            //  way: a "Z" button, a 6px disc, a 10px four-cell square, then the
            //  same four-cell square inlaid in the name pill. Every time the
            //  answer was one more pixel of ink, and ink was never the problem.
            //  An icon has to be *recognised* before it can be pressed, and a
            //  map of key ranges has no shape a musician already knows. A word
            //  does not need recognising. So it says ZONES, it owns its own
            //  slot at the left end of the strip, and the four cells survive as
            //  its left mark rather than as the whole control.
            //
            //  It also has its own slot rather than a corner of the pill, which
            //  is what lets it be pressed without the pill's "open the sample
            //  list" click being one pixel away.
            auto* zbtn = new Zone (*this, juce::String(), false);
            zbtn->glyph = Zone::zonesGlyph;
            zbtn->setTooltip ("Zone map");
            zbtn->onClick = [this] { if (onZones) onZones(); };
            zonesBtn_ = zbtn;
            zones_.add (zbtn);

            auto* prev = new Zone (*this, "<", false);
            prev->setTooltip ("Previous wavetable");
            prev->onClick = [this] { if (onPrev) onPrev(); };
            prev_ = prev;
            name_ = new Zone (*this, juce::String(), true);
            name_->setTooltip ("Wavetable list");
            name_->onClick = [this] { if (onBrowse) onBrowse(); };
            zones_.add (prev);
            zones_.add (name_);
            auto* next = new Zone (*this, ">", false);
            next->setTooltip ("Next wavetable");
            next->onClick = [this] { if (onNext) onNext(); };
            next_ = next;
            zones_.add (next);

            // Last, which is the position the [n/m] counter has always held:
            // it used to be part of the name's own text, which made a click
            // on it a click on "the sample list" - and the two things a sample
            // page has to reach are "which clip" and "which zone of that clip",
            // which one pill cannot be at the same time.
            auto* slotBtn = new Zone (*this, juce::String(), true);
            slotBtn->setTooltip ("Zone");
            slotBtn->onClick = [this] { if (onZoneSlot) onZoneSlot(); };
            zoneSlot_ = slotBtn;
            zones_.add (slotBtn);

            //  The editor's pair, added here so the loop below gives them the
            //  same treatment as everything else (cursor, bounds, visibility)
            //  - and then put away at the end of the constructor, because a
            //  strip that is not the sample page's must lay out exactly as it
            //  did before these two existed.
            auto* rst = new Zone (*this, juce::String(), false);
            rst->glyph = Zone::resetGlyph;
            rst->setTooltip ("Reset the edit");
            rst->onClick = [this] { if (onReset) onReset(); };
            reset_ = rst;
            zones_.add (rst);

            auto* exp = new Zone (*this, juce::String(), false);
            exp->glyph = Zone::exportGlyph;
            exp->setTooltip ("Drag the edited sample into a host or onto the desktop");
            exp->onDragOut = [this] { if (onExportDrag) onExportDrag(); };
            export_ = exp;
            zones_.add (exp);

            for (auto* z : zones_)
            {
                // The waveform underneath drags with the resize cursor; the
                // bar is a set of buttons and should say so.
                z->setMouseCursor (juce::MouseCursor::PointingHandCursor);
                addAndMakeVisible (z);
            }

            //  The one control here that is pulled rather than pressed says so
            //  with its cursor, the way it did when it lived on the picture.
            export_->setMouseCursor (juce::MouseCursor::DraggingHandCursor);

            zonesBtn_->setVisible (false);
            rst->setVisible (false);
            exp->setVisible (false);
        }

        void setWavetableName (juce::String text)
        {
            if (text == name_->text)
                return;
            name_->text = std::move (text);
            name_->repaint();
        }

        // The bar is a `< name >` strip, not a wavetable one - the filter page
        // already uses it for its model name, and the sample page uses it for
        // the loaded file. The tooltips therefore have to be settable rather
        // than baked into the constructor, which is what they were when the
        // wavetable page was the only caller.
        void setZoneTooltips (const juce::String& prev, const juce::String& name,
                              const juce::String& next)
        {
            if (prev_ != nullptr) prev_->setTooltip (prev);
            name_->setTooltip (name);
            if (next_ != nullptr) next_->setTooltip (next);
        }

        void setName (juce::String text) { setWavetableName (std::move (text)); }

        // ---- the name as a chip that fits it --------------------------------
        //
        //  On the oscillator and sample pages the strip is a row of *controls*
        //  and every zone is drawn as one: a filled rounded plate with an edge,
        //  because a bare glyph there read as punctuation between two controls
        //  rather than as a control of its own.
        //
        //  The filter's title line wanted the same family but not the same
        //  width, and that distinction cost two iterations on 2026-11-17. The
        //  stock pill stretched the name zone across the whole 380px strip, so
        //  a 70px word sat in a 380px empty box - a text field bolted onto the
        //  curve. Stripping the plate off entirely fixed the box and lost the
        //  colour: the line no longer matched the chips on DIST or DELAY.
        //
        //  What erra asked for, in his words, is that it be *coloured like the
        //  distortion's* - and what turned out to mean the colour, not a chip:
        //  the name is drawn in the pedal's accent with no plate behind it, at a
        //  width measured from the word (resized). The chevrons ride beside it
        //  while there is room; on the card's 89px copy they are dropped so the
        //  name still reads in full rather than "Analog : 12...".
        void setNameChip (bool on)
        {
            if (nameChip_ == on)
                return;

            nameChip_ = on;
            resized();
            repaint();
        }

        bool isNameChip() const { return nameChip_; }

        // Turns the ZONES chip on for the one page that has zones. Off is the
        // default because the bar is also the filter's model strip and the
        // wavetable's list strip, and neither has a key map behind it.
        //
        // This is a relayout, not just a repaint: the chip owns a slot of its
        // own, so a page that has no zones gets those pixels back for the name
        // instead of leaving a gap where a button used to be.
        void setZonesVisible (bool shouldShow)
        {
            if (zonesVisible_ == shouldShow)
                return;

            zonesVisible_ = shouldShow;

            if (zonesBtn_ != nullptr)
                zonesBtn_->setVisible (shouldShow);

            resized();
            repaint();
        }

        //  Whether the chip reads as lit. Kept separate from setZonesVisible()
        //  because they are two questions that were one bool until now: that one
        //  says "this page has a zone table behind it" - the REC page's take name
        //  has none - and this one says "the table is the face the picture is
        //  currently showing".
        void setZoneDotOn (bool on)
        {
            if (zoneDotOn_ == on)
                return;

            zoneDotOn_ = on;

            if (zonesBtn_ != nullptr)
            {
                zonesBtn_->lit = on;
                zonesBtn_->repaint();
            }
        }

        //  The [n/m] pill, shown only while there is more than one zone to be
        //  one of. Text and visibility arrive together because they are one
        //  answer: the count is what makes the pill mean anything, and a pill
        //  reading "[1/1]" is a control offering a choice of one.
        void setZoneSlot (juce::String text, bool shouldShow)
        {
            if (zoneSlot_ == nullptr)
                return;

            if (text == zoneSlot_->text && shouldShow == zoneSlotVisible_)
                return;

            zoneSlot_->text = std::move (text);
            zoneSlotVisible_ = shouldShow;
            zoneSlot_->setVisible (shouldShow);
            zoneSlot_->repaint();

            //  The name pill was drawing into this width a moment ago, so the
            //  layout has to be told the loan is over - without this the name
            //  keeps the shorter bounds it was given while the slot was on and
            //  the two part company the first time the count changes.
            resized();
        }

        //  Where the slot sits inside this bar. Empty when it is not on screen,
        //  which is also the honest answer to "where do I put the picker" - a
        //  picker anchored to a rectangle that is not there has no anchor.
        juce::Rectangle<int> zoneSlotBounds() const
        {
            return zoneSlot_ != nullptr && zoneSlot_->isVisible()
                     ? zoneSlot_->getBounds()
                     : juce::Rectangle<int>();
        }

        //  Whether each of the two editor controls has anything to do.
        //
        //  They arrive together because they go off together: an untouched
        //  sample is one with nothing to undo, and the crosshair belongs to a
        //  sample with a file behind it - so the pair is "this picture has an
        //  edit" and "this picture has a file", and the strip is told both at
        //  once rather than growing one control and then the other.
        //
        //  Reset is hidden outright when there is nothing to undo, the rule the
        //  picture's own glyph used ("a glyph that is always there and usually
        //  inert is a glyph nobody presses"); the crosshair stays and goes
        //  quiet instead, because the answer to "why can I not drag this" has to
        //  be visible rather than in a tooltip.
        void setEditActions (bool canReset, bool canExport)
        {
            if (reset_ == nullptr || export_ == nullptr)
                return;

            if (canReset == resetArmed_ && canExport == exportArmed_)
                return;

            resetArmed_ = canReset;
            exportArmed_ = canExport;
            applyActions();
        }

        //  Whether this strip carries the two controls at all.
        //
        //  Off unless a page asks, for the reason setZonesVisible gives: the bar
        //  is three pages' control strip - the wavetable's list, the filter's
        //  model name, the sample's file - and only one of them has an editor
        //  under it. The other two would get a reset glyph that resets nothing
        //  and a crosshair with no file to pull out.
        //
        //  A flag rather than a third argument to setEditActions, because it is
        //  the page's decision and is made once, while the arms are facts about
        //  the sample and change on every trim.
        void setActionsVisible (bool shouldShow)
        {
            if (actionsVisible_ == shouldShow)
                return;

            actionsVisible_ = shouldShow;
            applyActions();
        }

        //  The two rectangles on screen, for the trace. The picture's editor
        //  still publishes them under the names it always used - a probe that
        //  knows where the crosshair is should not have to care which component
        //  ends up drawing it.
        juce::Rectangle<int> resetScreenBounds() const
        {
            return reset_ != nullptr && reset_->isShowing()
                     ? reset_->getScreenBounds()
                     : juce::Rectangle<int>();
        }

        juce::Rectangle<int> exportScreenBounds() const
        {
            return export_ != nullptr && export_->isShowing()
                     ? export_->getScreenBounds()
                     : juce::Rectangle<int>();
        }

        void paint (juce::Graphics& g) override
        {
            //  Order matters, and it was wrong: the plate below is an OPAQUE
            //  fill of the whole bar (kWidgetBg, then the accent wash), so a
            //  dot painted before it is erased on the very same frame. That is
            //  why the oscillator row showed no dot at all while moduleDot_ was
            //  true and dotArea_ carried a real rectangle - the plate covered
            //  it every time. The dot now goes last, on both paths.
            if (! wholeBar_)
            {
                paintModuleDot (g);
                return;
            }

            auto r = getLocalBounds().toFloat();
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (r, 4.0f);

            if (moduleOn_)
            {
                //  A wash, not a fill: three oscillators are usually all on, and
                //  three saturated plates next to the filter's white chip read as
                //  "the oscillators are the selected ones".
                g.setColour (accent_.withAlpha (0.10f));
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour (accent_.withAlpha (0.42f));
            }
            else
            {
                //  Off has to be DARKER than the row, not the same colour as it:
                //  kWidgetBg is the row's own fill, so an off plate painted in it
                //  vanished into the row and read as "no plate at all".
                g.setColour (osui::kBody.withAlpha (0.25f));
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour (osui::kBody.withAlpha (0.45f));
            }
            g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

            paintModuleDot (g);
        }

        //  The module's on/off lamp. Split out of paint() so it can be called
        //  after the plate instead of before it - see the note there.
        void paintModuleDot (juce::Graphics& g)
        {
            if (! moduleDot_ || dotArea_.isEmpty())
                return;

            paintDot (g, dotArea_.toFloat(), moduleOn_, accent_);
        }

        //  Eight pixels of flat colour: the whole of "this module is on" on a
        //  name row, and the same thing on the FILTER column's two tabs.
        //
        //  Static and taking its colour because that column's header is
        //  paint-only (no Button behind it), which is also why it used to call
        //  ControlSwitch::paintLamp. That lamp is a socket with a bulb in it -
        //  recessed, raised, glowing - and at 15px next to this row's 8px disc
        //  the two read as different controls for the same state. One shape,
        //  written once, called from both.
        static void paintDot (juce::Graphics& g, juce::Rectangle<float> area,
                              bool on, juce::Colour accent, bool hot = false)
        {
            const auto dot = area.withSizeKeepingCentre (8.0f, 8.0f);

            juce::Colour ink = on ? accent : osui::kBodyText.withAlpha (0.32f);
            if (hot)
                ink = on ? ink.brighter (0.25f) : ink.withAlpha (0.50f);

            g.setColour (ink);
            g.fillEllipse (dot);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            //  Only reaches here when no zone was hit - in this mode the name
            //  zone is text-sized, so most of the plate is bare.
            if (wholeBar_ && onToggleModule != nullptr)
                onToggleModule();
            //  With a dot, the dot is the target and the rest of the strip is
            //  not: the row already belongs to the name there.
            else if (moduleDot_ && dotArea_.contains (e.getPosition())
                     && onToggleModule != nullptr)
                onToggleModule();
        }

        void resized() override
        {
            auto r = getLocalBounds();
            const int arrow = 15;

            //  Bare: the strip is as wide as `< name >` and no wider, anchored
            //  left in whatever the caller gave it. Without this the name zone
            //  takes the whole 380px the filter hands it, and a 380px plate with
            //  an 8px word in the middle is the "empty box" setNameChip is about. The
            //  name's own width is read from the same font it is drawn in, so the
            //  strip cannot clip the word it is sized to hold.
            //  Two widths, both measured from the word itself:
            //    wide   - word + 12, with the two 15px chevrons beside it
            //    narrow - word + 12 and no chevrons, because the card's copy is
            //             89px and two arrows would leave the name 59px, which
            //             is the "Digital : ..." erra photographed on
            //             2026-11-17. He wants it in full, and a card cannot
            //             step anyway - the name still opens the list.
            narrow_ = false;
            if (nameChip_ && name_ != nullptr)
            {
                //  +10, the 5px the word keeps off the arrows either side. It
                //  was +14 while there was a plate whose padding had to be part
                //  of the measurement; with the plate gone the extra 4px would
                //  only push the arrows away from the word.
                const int textW = (int) std::ceil (osui::labelFont (11.0f)
                                                       .getStringWidthFloat (name_->text)) + 10;
                const int withArrows = textW + arrow * 2;

                if (withArrows <= r.getWidth())
                    r.setWidth (withArrows);
                else
                {
                    r.setWidth (juce::jmin (r.getWidth(), textW));
                    narrow_ = true;
                }
            }

            //  Left to right, which is the order the user asked for:
            //
            //      [ZONES] [reset?] [<] name [>] [n/m] [export?]
            //
            //  It was `< [reset] name [n/m] [export] >` - the arrows were the
            //  outermost things on the strip, so the two controls that bracket
            //  the name read as the strip's own edges and the two edit glyphs
            //  sat in the middle of it, between the name and the counter. On the
            //  page that read as five unrelated things in a row. Now the arrows
            //  touch the name they move through and the strip ends on the two
            //  things that are not "which clip": the counter and the drag.
            const int chipW = juce::roundToInt (Zone::zonesChipWidth());
            if (zonesBtn_ != nullptr)
                zonesBtn_->setBounds (zonesBtn_->isVisible() ? r.removeFromLeft (chipW)
                                                             : juce::Rectangle<int>());

            //  A control that is not on screen gives its width back instead of
            //  holding a hole open. The reset glyph is hidden whenever there is
            //  no edit, and a reserved-but-empty slot would leave the name pill
            //  18px short of its own strip for a reason nobody can see - an
            //  empty rectangle is also the honest bounds for something that is
            //  not there, which is what resetScreenBounds() is about to answer.
            //
            //  Both ask their own component, which is the flag applyActions()
            //  sets and the flag the painter reads: there is one answer to "is
            //  the reset glyph on screen" and this is a reader of it rather than
            //  a second opinion.
            if (zonesBtn_ != nullptr && zonesBtn_->isVisible())
                r.removeFromLeft (4);       // the chip's own right margin

            if (reset_ != nullptr)
                reset_->setBounds (reset_->isVisible() ? r.removeFromLeft (kActionW)
                                                       : juce::Rectangle<int>());

            //  Narrow chip: the chevrons get nothing rather than a slice of the
            //  name. An empty rectangle is also what "not on screen" means to
            //  JUCE, so they stop painting and stop taking clicks in one move.
            if (prev_ != nullptr)
                prev_->setBounds (narrow_ ? juce::Rectangle<int>()
                                          : r.removeFromLeft (arrow));

            if (export_ != nullptr)
                export_->setBounds (export_->isVisible() ? r.removeFromRight (kActionW)
                                                         : juce::Rectangle<int>());

            if (zoneSlot_ != nullptr)
                zoneSlot_->setBounds (zoneSlotVisible_ ? r.removeFromRight (kZoneSlotW)
                                                       : juce::Rectangle<int>());

            if (next_ != nullptr)
                next_->setBounds (narrow_ ? juce::Rectangle<int>()
                                          : r.removeFromRight (arrow));

            //  The dot takes its slice before either layout rule runs: it has to
            //  be placed in BOTH modes, and the plate branch below is the one a
            //  column actually takes - giving it the slice only in the else
            //  branch is what left dotArea_ empty and the dot unpainted.
            //
            //  The arrow glyph paints a couple of pixels past its own 15px slice,
            //  so the dot starts after a small gap - otherwise the chevron sits
            //  on top of it.
            if (moduleDot_)
                r.removeFromLeft (7);

            dotArea_ = moduleDot_ ? r.removeFromLeft (14) : juce::Rectangle<int>();

            //  The dot only ever hangs off the left arrow, so the name was being
            //  centred in "everything the dot did not take" - a zone 21px wider
            //  on the right than on the left, which put the label 10.5px past
            //  the plate's own centre. On a row of three oscillators that reads
            //  as the name not being centred at all, which is exactly what it
            //  is. The dot's slot is mirrored on the right before the name is
            //  placed: the arrows still own the two ends, the lamp still hangs
            //  by the left one, and the name lands on the plate's centre line.
            //
            //  Guarded because the strip is also the sample page's: on a narrow
            //  bar the mirrored slot must not eat the name it is there to
            //  centre - 40px is the smallest box setBounds below will give it.
            if (moduleDot_)
                r.removeFromRight (juce::jlimit (0, 21, r.getWidth() - 40));

            if (wholeBar_)
            {
                //  Text-sized, not strip-sized: what the name zone does not
                //  cover is the plate, and the plate is the module switch.
                const int tw = (int) std::ceil (osui::labelFont (10.0f)
                                                    .getStringWidthFloat (name_->text)) + 22;
                auto inner = r.reduced (1, 0);
                name_->setBounds (inner.withSizeKeepingCentre (
                    juce::jmin (inner.getWidth(), juce::jmax (40, tw)),
                    inner.getHeight()));
            }
            else
            {
                name_->setBounds (r.reduced (1, 0));
            }
        }

        //  The name pill itself - what a menu about this bar should hang from.
        //
        //  Passing the whole bar as the target put the library list at the top
        //  *left* of the strip, up to 340px away from the pill that was clicked,
        //  because JUCE left-aligns a menu with its target and the target was
        //  the bar. The pill is the thing the pointer is on; it is also what the
        //  menu is about.
        juce::Component& namePill() { return *name_; }

        // Published on every sync rather than from resized(): resized() runs
        // during layout, before the bar is on screen, so a test that watched
        // it there would never see a rectangle.
        void publishNameRect() const
        {
            if (moddrag::traceEnabled() && isShowing() && name_->isShowing())
                moddrag::trace ("wtname  screen " + name_->getScreenBounds().toString());

            //  The zone entry publishes with them: a probe that proves "the
            //  drawn chip is where the click lands" wants its rectangle from the
            //  component that both paints it and receives the press, not from
            //  pixels. The token is still `wtdot` - it has moved from the pill's
            //  inlaid dot to a slot of its own, but it is still "the control
            //  that opens the zone map", and renaming it would break the probes
            //  that already exist without telling them anything new.
            if (moddrag::traceEnabled() && isShowing()
                && zonesBtn_ != nullptr && zonesBtn_->isShowing())
                moddrag::trace ("wtdot   screen " + zonesBtn_->getScreenBounds().toString());

            //  The slot travels with the name for the same reason and by the
            //  same door: the picker is anchored to it, so a test that cannot
            //  find the slot cannot open the picker at all.
            if (moddrag::traceEnabled() && isShowing()
                && zoneSlot_ != nullptr && zoneSlot_->isShowing())
                moddrag::trace ("wtzslot screen " + zoneSlot_->getScreenBounds().toString());
        }

    private:
        //  Wide enough for the longest the counter gets - "[128/128]" is 9
        //  characters at labelFont(10) - and no wider, because every pixel here
        //  is a pixel the sample's name is not drawing into.
        static constexpr int kZoneSlotW = 44;

        //  The editor's two slots. A glyph with an arrowhead needs the room, and
        //  the next size up would start borrowing it from the name: at 18 the
        //  crosshair and the reset arc draw at the scale they were drawn on the
        //  picture (kExportSize was 22, inside a strip that gave it 4px of
        //  margin on each side).
        static constexpr int kActionW = 18;

        //  One place that decides whether each of the two controls is on screen,
        //  from the page's flag and the sample's two facts. Both setters above
        //  end here rather than each writing visibility itself, so "the strip is
        //  not carrying these" and "there is nothing to reset" cannot disagree
        //  about the state of one component.
        void applyActions()
        {
            //  Reset goes away when there is nothing to undo - the rule the
            //  picture's own glyph had, "a glyph that is always there and usually
            //  inert is a glyph nobody presses".
            reset_->setVisible (actionsVisible_ && resetArmed_);

            //  The crosshair does not. It stays on screen and goes quiet instead,
            //  because the answer to "why can I not drag this" has to be visible
            //  rather than in a tooltip - which is what the picture it came from
            //  did, and the reason it was drawn greyed rather than not at all.
            export_->setVisible (actionsVisible_);
            export_->dim = ! exportArmed_;
            export_->repaint();

            //  The name pill was drawing into these widths a moment ago - same
            //  loan as the counter's, and the same reason it has to be called
            //  off: without the relayout the pill keeps the shorter rectangle
            //  it was handed and the two part company on the first trim.
            resized();
        }

        // One hit zone. Everything here is a button and is drawn like one: the
        // name as a pill, the arrows as rounded boxes, the two editor controls
        // as glyphs. It used to be "the name draws as a pill so it reads as
        // clickable; the arrows are bare glyphs" - and on the page the bare
        // glyphs read as punctuation between two controls rather than as two
        // more controls.
        struct Zone : public juce::Component, public juce::SettableTooltipClient
        {
            Zone (WavetableBar& ownerIn, juce::String initial, bool isNameIn)
                : owner (ownerIn), text (std::move (initial)), isName (isNameIn) {}

            //  Which of the two drawn shapes this slot is. A letter would be a
            //  letter standing in for an arrow, and this strip already has two
            //  literal `<` `>` whose meaning is a different one.
            enum Glyph { noGlyph, resetGlyph, exportGlyph, zonesGlyph };

            std::function<void()> onClick;

            //  A press that is meant to become a drag. Only the export has one:
            //  the gesture is "take hold and pull the file out", which is not a
            //  click and cannot be spelled as one.
            std::function<void()> onDragOut;

            juce::String text;
            bool isName = false;
            bool hover_ = false;
            Glyph glyph = noGlyph;

            //  Drawn quiet rather than hidden. The crosshair is the one control
            //  in this strip whose absence has a reason - there is no file
            //  behind the sample - and a reason the user cannot read is a
            //  control that looks broken.
            bool dim = false;

            //  Cleared on the press rather than on the release. The export hands
            //  the file to the OS, which owns the mouse from then on, so the
            //  release this would normally be reset by never arrives.
            bool dragFired_ = false;

            //  Lit or dark. This is the page's state rather than this
            //  component's: the chip flips the picture above over to the zone
            //  table, and which way that flip went is something only the strip
            //  can say - both faces fill the same rectangle, so nothing else on
            //  the page distinguishes them.
            bool lit = false;

            //  The zone entry's width, and the one place it is decided. Three
            //  numbers have to agree on it - the padding the painter draws, the
            //  slice resized() gives this component, and the text it has to fit
            //  - so it is computed from those three and read by both.
            //
            //  It has been four things: a "Z" button (a letter that says nothing
            //  about key ranges), a 6px disc at accent 0.22 (quieter than the
            //  pill's own border), a 10px four-cell square, and then that same
            //  square inlaid in the name pill's corner. Each time the answer was
            //  one more pixel of ink, which was the wrong axis - an icon has to
            //  be *recognised* before it can be pressed, and a table of key
            //  ranges has no shape a musician already knows. A word does not
            //  need recognising. So the fourth version says ZONES, in a slot of
            //  its own, with the four cells kept as its left mark.
            static constexpr const char* kEntryText = "ZONES";

            //  9, not 8: after the chip is inset by 1px on each side (see
            //  paintGlyph, which uses the same inset the arrow slots do) an
            //  8px pad leaves the word 2px of slack, and "ZONES" is drawn with
            //  ellipsis when it does not fit.
            static constexpr float kEntryPad = 9.0f;
            static constexpr float kEntryGlyph = 9.0f;
            static constexpr float kEntryGap = 4.0f;

            static float zonesChipWidth()
            {
                return kEntryPad + kEntryGlyph + kEntryGap
                       + osui::labelFont (9.0f).getStringWidthFloat (kEntryText)
                       + kEntryPad;
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                auto r = getLocalBounds().toFloat();
                if (isName)
                {
                    //  The filter's title line: accent ink, no plate.
                    //
                    //  Three answers, and erra shot down the first two - which
                    //  is worth writing down, because both looked reasonable:
                    //
                    //  1. the stock pill - a strip-wide plate (380px around an
                    //     8px word) that read as an empty text field above the
                    //     curve;
                    //  2. a plate that hugged the word, in the accent - which is
                    //     what "coloured like DIST" sounded like, and which he
                    //     then circled in a screenshot: *the box itself* is what
                    //     he did not want;
                    //  3. this. The word, in the pedal's accent, at full colour.
                    //     What he meant by "colour like DIST" was the colour, not
                    //     the chip - a box drawn around a label is one more
                    //     rectangle between the eye and the curve, and F.FX
                    //     already has four.
                    //
                    //  So: no fill, no edge, and the width is still measured
                    //  from the word (resized) so the arrows sit next to it
                    //  rather than at the ends of a 380px strip.
                    if (owner.nameChip_)
                    {
                        //  The card's 89px copy drops a step: at 11.5 the full
                        //  "Analog : 12dB" is ~88px and would clip back to
                        //  "Analog : 12...", which is what erra asked to have
                        //  shown in full.
                        g.setColour (owner.accent_.withAlpha (hover_ ? 1.0f : 0.88f));
                        g.setFont (osui::labelFont (owner.narrow_ ? 9.0f : 11.0f));
                        g.drawText (text, r, juce::Justification::centred, true);
                        return;
                    }

                    //  In whole-bar mode the plate is the owner's: a second
                    //  rounded rectangle here would put the pill back inside
                    //  the strip and we would be where we started.
                    if (! owner.wholeBar_)
                    {
                        g.setColour (osui::kWidgetBg);
                        g.fillRoundedRectangle (r, 3.0f);
                        g.setColour (owner.accent_.withAlpha (hover_ ? 0.85f : 0.40f));
                        g.drawRoundedRectangle (r, 3.0f, 1.0f);
                    }

                    //  The pill is the name and nothing else, again. The zone
                    //  entry sat in its left corner for one version and had to
                    //  go: a 51px chip sharing a 200px pill with the file name
                    //  is a pill with two controls in it, and the smaller one
                    //  was the one nobody found.
                    g.setColour (hover_ ? osui::kHeadingText : osui::kBodyText);
                    g.setFont (osui::labelFont (10.0f));
                    g.drawText (text, r, juce::Justification::centred, true);
                    return;
                }

                if (glyph != noGlyph)
                {
                    paintGlyph (g, r);
                    return;
                }

                //  Chip mode: the arrows are the pedal's accent too, and they sit
                //  either side of the word at its own size. On the card's 89px
                //  copy there is no room for them and resized() gives them
                //  nothing; see narrow_.
                if (owner.nameChip_)
                {
                    g.setColour (owner.accent_.withAlpha (hover_ ? 1.0f : 0.55f));
                    g.setFont (osui::labelFont (12.0f));
                    g.drawText (text, r, juce::Justification::centred, true);
                    return;
                }

                //  The arrows used to be bare glyphs, on the theory that the
                //  name pill was the one control on this strip and they were
                //  its punctuation. On the page they read exactly like
                //  punctuation: `> ` sitting between a pill and a counter is a
                //  chevron somebody typed, not a thing with a hit area. Same
                //  complaint the zone dot answered, same fix - give the click
                //  target the vocabulary the pill already uses, a filled
                //  rounded rectangle with an edge, so "this is a button" is
                //  visible before the pointer arrives. The wash stays under the
                //  glyph rather than around it: 15px is a slot, not a panel,
                //  and a box drawn at full slot height would crowd the strip.
                //  Whole-bar mode: the arrows are punctuation again, because
                //  the strip is one button and two boxes inside it would put
                //  three borders back on one row.
                if (owner.wholeBar_)
                {
                    g.setColour (hover_ ? osui::kHeadingText
                                        : osui::kBodyText.withAlpha (0.42f));
                    g.setFont (osui::labelFont (12.0f));
                    g.drawText (text, r, juce::Justification::centred, true);
                    return;
                }

                auto slot = r.reduced (1.0f, 2.5f);
                g.setColour (osui::kWidgetBg);
                g.fillRoundedRectangle (slot, 3.0f);
                g.setColour (owner.accent_.withAlpha (hover_ ? 0.70f : 0.26f));
                g.drawRoundedRectangle (slot, 3.0f, 1.0f);

                g.setColour (hover_ ? osui::kHeadingText : osui::kBodyText.withAlpha (0.72f));
                g.setFont (osui::labelFont (12.0f));
                g.drawText (text, r, juce::Justification::centred, true);
            }

            //  The sample page's two controls, drawn at the size a 18x17 slot
            //  can hold. Both keep the shape they had on the picture - the reset
            //  arc with its head, the export crosshair inside its rounded box
            //  with its four arrowheads - so what moved is the recognisable
            //  thing itself rather than a letter that means the same.
            void paintGlyph (juce::Graphics& g, juce::Rectangle<float> r)
            {
                const auto c = r.getCentre();

                if (glyph == zonesGlyph)
                {
                    //  The chip fills the slot resized() gave it, so what is
                    //  drawn and what is pressable are the same rectangle by
                    //  construction rather than by two calculations that have to
                    //  stay equal.
                    //
                    //  Off is an outline plus accent ink; on is the accent fill
                    //  with the word knocked out in the widget background, so
                    //  "the map is open" and "this chip is lit" stay one fact.
                    //
                    //  The inset is the arrows' own (1, 2.5): the two sit side
                    //  by side, and a chip 2px taller than the button next to it
                    //  reads as a different class of thing rather than as the
                    //  first of the same row.
                    const auto chip = r.reduced (1.0f, 2.5f);

                    if (lit)
                    {
                        g.setColour (owner.accent_);
                        g.fillRoundedRectangle (chip, 3.0f);
                    }
                    else
                    {
                        g.setColour (owner.accent_.withAlpha (hover_ ? 0.22f : 0.13f));
                        g.fillRoundedRectangle (chip, 3.0f);
                        g.setColour (owner.accent_.withAlpha (hover_ ? 0.95f : 0.72f));
                        g.drawRoundedRectangle (chip.reduced (0.5f), 2.5f, 1.0f);
                    }

                    const auto ink = lit ? osui::kWidgetBg
                                         : owner.accent_.withAlpha (hover_ ? 1.0f : 0.85f);

                    //  Four cells, kept from the three versions that were only
                    //  a glyph: the map above is a table of key ranges, and four
                    //  squares is that table at icon size. Now it is the chip's
                    //  left mark rather than the whole control - which is the
                    //  point. The word carries the meaning; the cells carry the
                    //  family resemblance.
                    const auto origin = juce::Rectangle<float> (kEntryGlyph, kEntryGlyph)
                                            .withCentre ({ chip.getX() + kEntryPad
                                                               + kEntryGlyph * 0.5f,
                                                           chip.getCentreY() });
                    g.setColour (ink);
                    for (int i = 0; i < 4; ++i)
                        g.fillRect (juce::Rectangle<float> (2.2f, 2.2f)
                                        .withCentre ({ origin.getCentreX()
                                                           + (i % 2 == 0 ? -1.8f : 1.8f),
                                                       origin.getCentreY()
                                                           + (i < 2 ? -1.8f : 1.8f) }));

                    g.setColour (ink);
                    g.setFont (osui::labelFont (9.0f));
                    g.drawText (kEntryText,
                                chip.withTrimmedLeft (kEntryPad + kEntryGlyph + kEntryGap)
                                    .withTrimmedRight (kEntryPad * 0.5f),
                                juce::Justification::centredLeft, true);
                    return;
                }

                if (glyph == resetGlyph)
                {
                    g.setColour (hover_ ? osui::kHeadingText
                                        : osui::kBodyText.withAlpha (0.75f));
                    juce::Path arc;
                    arc.addCentredArc (c.x, c.y, 3.6f, 3.6f, 0.0f,
                                       -juce::MathConstants<float>::halfPi,
                                       1.15f * juce::MathConstants<float>::pi, true);
                    g.strokePath (arc, juce::PathStrokeType (1.4f));
                    juce::Path head;
                    head.addTriangle (c.x + 0.8f, c.y - 5.2f, c.x + 4.7f, c.y - 3.7f,
                                      c.x + 1.2f, c.y - 1.4f);
                    g.fillPath (head);
                    return;
                }

                const auto box = r.withSizeKeepingCentre (14.0f, 14.0f);
                g.setColour (osui::kTextBg.withAlpha (dim ? 0.45f : 0.75f));
                g.fillRoundedRectangle (box, 4.0f);
                g.setColour ((dim ? osui::kOffText : owner.accent_)
                                 .withAlpha (hover_ && ! dim ? 0.95f : 0.62f));
                g.drawRoundedRectangle (box, 4.0f, 1.0f);

                constexpr float arm = 4.6f, wing = 1.8f;
                juce::Path cross;
                cross.startNewSubPath (c.x - arm, c.y);
                cross.lineTo (c.x + arm, c.y);
                cross.startNewSubPath (c.x, c.y - arm);
                cross.lineTo (c.x, c.y + arm);
                g.strokePath (cross, juce::PathStrokeType (1.2f));

                juce::Path arrows;
                arrows.addTriangle (c.x - arm, c.y, c.x - arm + wing, c.y - wing,
                                    c.x - arm + wing, c.y + wing);
                arrows.addTriangle (c.x + arm, c.y, c.x + arm - wing, c.y - wing,
                                    c.x + arm - wing, c.y + wing);
                arrows.addTriangle (c.x, c.y - arm, c.x - wing, c.y - arm + wing,
                                    c.x + wing, c.y - arm + wing);
                arrows.addTriangle (c.x, c.y + arm, c.x - wing, c.y + arm - wing,
                                    c.x + wing, c.y + arm - wing);
                g.fillPath (arrows);
            }

            void mouseDown (const juce::MouseEvent&) override
            {
                //  The press is where the drag's one-shot latch is cleared, not
                //  the release: see dragFired_.
                dragFired_ = false;
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (onDragOut == nullptr || dragFired_)
                    return;

                //  A threshold, because a press that wobbles by a pixel is a
                //  click and the export bakes a file - doing that on a click
                //  would put a .wav on disk for a gesture that meant "select".
                if (e.getDistanceFromDragStart() < 6)
                    return;

                dragFired_ = true;
                onDragOut();
            }

            void mouseEnter (const juce::MouseEvent&) override { hover_ = true; repaint(); }
            void mouseExit (const juce::MouseEvent&) override { hover_ = false; repaint(); }
            void mouseUp (const juce::MouseEvent& e) override
            {
                if (! e.mouseWasClicked())
                    return;

                //  Published because "the zone map's button did nothing" has two
                //  very different causes - the press never arrived, or it arrived
                //  and the page refused - and a screenshot cannot tell them
                //  apart: both leave the same picture on screen. This line is
                //  the half that says the click reached the control. It keeps
                //  the `zonedot` token it has always had, because the control
                //  moved but the question the probe asks did not.
                if (glyph == zonesGlyph && moddrag::traceEnabled())
                    moddrag::trace ("zonedot press at " + e.position.toString());

                if (onClick)
                    onClick();
            }

            WavetableBar& owner;
        };

        ostheme::ThemeColour accent_;
        juce::OwnedArray<Zone> zones_;
        Zone* name_ = nullptr;

        //  Named rather than reached through zones_[i]: the strip has seven
        //  slots now and four of them are optional, so an index is a number that
        //  means something else the moment a slot is added - which is exactly
        //  what adding the ZONES chip did to the three indices that were here.
        Zone* zonesBtn_ = nullptr;
        Zone* prev_ = nullptr;
        Zone* next_ = nullptr;

        //  See setWholeBar: the strip draws its own plate and the plate is the
        //  module's state. Off by default, so the sample page's bar - which has
        //  a counter, a zone slot and two edit glyphs - is untouched.
        bool wholeBar_ = false;
        bool nameChip_ = false;                   // chip mode - see setNameChip
        bool narrow_ = false;                 // no room for the chevrons
        bool moduleOn_ = true;
        bool moduleDot_ = false;              // column mode: dot instead of plate
        juce::Rectangle<int> dotArea_;        // where that dot is, for the hit test
        Zone* zoneSlot_ = nullptr;
        Zone* reset_ = nullptr;
        Zone* export_ = nullptr;
        bool zonesVisible_ = false;

        //  Whether each of the editor's two controls has anything to do. See
        //  setEditActions: they are kept as state as well as visibility because
        //  resized() lays the strip out from the state, and a relayout that read
        //  it back off the components could only ever agree with itself.
        bool resetArmed_ = false;
        bool exportArmed_ = false;

        //  Whether this strip carries them at all. See setActionsVisible.
        bool actionsVisible_ = false;

        //  Whether the dot is drawn lit - i.e. whether the zone table is the
        //  face the picture is showing. See setZoneDotOn.
        bool zoneDotOn_ = false;
        bool zoneSlotVisible_ = false;
    };

    // ---- O-3: the sentence field the table menu opens ----------------------
    //
    //  An overlay, not a strip. The field is only ever wanted in the moment
    //  the menu has just asked for it, and a permanent one costs the picture
    //  16px of its 131 to say nothing the rest of the time. Vital draws its own
    //  over the wavetable picture (ttwt_overlay_ / ttwt_,
    //  oscillator_section.cpp:465-492) for the same reason: the field is about
    //  the picture underneath it, so it belongs on top of it, not beside it.
    //
    //  Self-drawn rather than a juce::CallOutBox or an AlertWindow - both are
    //  added to the desktop, and a desktop component does not inherit the
    //  editor's LookAndFeel (ErraSynthEditor.cpp:1625 sets it on the editor, not
    //  globally), so either would come up in the stock V4 light skin on a
    //  near-black panel. Its own paint() has no such problem, and being a child
    //  means it dies with the view rather than outliving it.
    class TtwtPrompt : public juce::Component
    {
    public:
        //  Handed the trimmed, non-empty sentence. Committing hides the prompt,
        //  so the caller never has to put it away itself.
        std::function<void (const juce::String&)> onCommit;

        explicit TtwtPrompt (ostheme::ThemeColour accent) : accent_ (accent)
        {
            field_.setMultiLine (false, false);
            field_.setReturnKeyStartsNewLine (false);
            field_.setTextToShowWhenEmpty ("type a sentence, then return",
                                           osui::kBodyText.withAlpha (0.42f));
            field_.setFont (osui::labelFont (12.0f));
            field_.setJustification (juce::Justification::centredLeft);
            ostheme::skinColour (field_, juce::TextEditor::backgroundColourId, osui::kFieldBg);
            ostheme::skinColour (field_, juce::TextEditor::textColourId, osui::kBodyText);
            ostheme::skinColour (field_, juce::TextEditor::outlineColourId, osui::kBorder);
            //  Deliberately *not* SkinAware. `accent_` arrives as an already
            //  resolved colour from the oscillator that opened this prompt, not
            //  as a slot, so there is nothing here for a table change to
            //  re-derive - converting it to a slot means changing who calls this
            //  constructor, and the prompt is rebuilt per gesture anyway.
            field_.setColour (juce::TextEditor::focusedOutlineColourId,
                              accent_.withAlpha (0.9f));
            field_.setColour (juce::TextEditor::highlightColourId,
                              accent_.withAlpha (0.35f));
            //  Vital caps the sentence at 100 characters (kMaxTTWTLength,
            //  oscillator_section.cpp:70). Past that the table is longer than
            //  anyone will scrub through and the wait is all down to the voice.
            field_.setInputRestrictions (100);
            field_.onReturnKey = [this] { commit(); };
            field_.onEscapeKey = [this] { setVisible (false); };
            addAndMakeVisible (field_);

            title_.setText ("TEXT TO WAVETABLE", juce::dontSendNotification);
            title_.setFont (osui::labelFont (9.5f));
            ostheme::skinColour (title_, juce::Label::textColourId, accent_, 0.9f);
            title_.setJustificationType (juce::Justification::centredLeft);
            title_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (title_);

            hint_.setText ("return builds the table      esc closes",
                           juce::dontSendNotification);
            hint_.setFont (osui::labelFont (9.5f));
            ostheme::skinColour (hint_, juce::Label::textColourId, osui::kBodyText, 0.45f);
            hint_.setJustificationType (juce::Justification::centredLeft);
            hint_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (hint_);
        }

        //  Focus arrives with visibility, so the caller only has to say "show
        //  it" - a prompt you then have to click into would be a worse field
        //  than the strip this replaced. Select-all so a second sentence can be
        //  typed straight over the first.
        void visibilityChanged() override
        {
            if (! isVisible())
                return;

            field_.selectAll();
            publishRect();

            //  Deferred by one message: visibilityChanged() runs inside
            //  setVisible(), and a component that has only just become visible
            //  is not yet "showing" through its peer - grabKeyboardFocus() on
            //  such a component is a no-op, and the field would come up with no
            //  caret at all.
            juce::Component::SafePointer<TtwtPrompt> safe (this);
            juce::MessageManager::callAsync ([safe]
            {
                if (safe != nullptr)
                    safe->field_.grabKeyboardFocus();
            });
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            auto r = getLocalBounds().toFloat();
            g.setColour (osui::kPageBg.withAlpha (0.95f));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (accent_.withAlpha (0.65f));
            g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (osui::metrics::kPageEdgeX,
                                               osui::metrics::kPageEdgeY);
            const int titleH = 12, gap = 5, hintH = 11;

            //  The field sits in the middle of whatever height the picture left
            //  us, so a single-frame table - which reserves no caption line -
            //  does not leave the text hugging the top edge.
            auto col = r.withSizeKeepingCentre (r.getWidth(),
                                                titleH + gap + kFieldH + gap + hintH);
            title_.setBounds (col.removeFromTop (titleH));
            col.removeFromTop (gap);
            field_.setBounds (col.removeFromTop (kFieldH));
            col.removeFromTop (gap);
            hint_.setBounds (col.removeFromTop (hintH));

            //  Published from layout rather than from the view's sync: this is
            //  only ever on screen after the menu has closed, long after every
            //  layout has settled, so the stale-origin trap the name pill has to
            //  dodge does not apply. Sent again from visibilityChanged() because
            //  the common case - show, at a size that has not changed since the
            //  last hide - reaches no resized() at all.
            if (isVisible())
                publishRect();
        }

    private:
        //  The field's screen rectangle, for the test that drives this: it is
        //  the only place a character can land, and it is not derivable from the
        //  view's rectangle.
        void publishRect()
        {
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("ttwtprompt  screen " + getScreenBounds().toString()
                                + "  field " + field_.getScreenBounds().toString());
        }

        void commit()
        {
            const juce::String sentence = field_.getText().trim();
            if (sentence.isEmpty())
                return;

            //  Hidden first: setVisible(false) runs visibilityChanged() and
            //  hands focus back, but the sentence is a copy by then and the
            //  callback is free to put a "Synthesizing..." caption on the
            //  picture.
            setVisible (false);
            if (onCommit)
                onCommit (sentence);
        }

        static constexpr int kFieldH = 22;
        // kFieldBg moved to osui (ErraSynthTheme.h) when the loose hex literals
        // were collected: it was a palette colour living inside a paint routine,
        // which is exactly what a skin cannot reach.

        ostheme::ThemeColour accent_;
        juce::TextEditor field_;
        juce::Label title_, hint_;
    };

    // The wavetable position bar along a WaveView's right edge - the same
    // control Vital hangs off its wavetable's side.
    //
    // A component of its own rather than a juce::Slider because the travel is
    // not a normalised 0..1: the bar is *one step per frame*. The engine's
    // parameter is 0..256 (its own table's nominal frame count), but a real
    // table may hold 3 frames or 256, and a bar that wrote the raw 0..256 range
    // would step through 253 empty frames on a 3-frame table. This maps the
    // bar's travel onto 0..frames-1 and rounds to the nearest whole frame, so
    // one pixel of drag is never worth more than one audible frame and the two
    // ends of the bar are always exactly the first and last frame the table
    // actually has.
    //
    // It writes through setControlValue(), the one write path, and reads the
    // *driven* value back the same way the picture does - so a modulator on
    // osc_N_wave_frame moves the handle as well as the waveform.
    //  ---- a horizontal bar for a continuous parameter ----------------------
    //
    //  CUTOFF used to be a dial in a 66px cell over a range of 8..136 notes:
    //  four turns of the wrist to cross it, and no way to see where in the range
    //  you were. A bar shows the whole range and puts its handle at the value.
    //  That is also what Vital does with this parameter (the response curve's
    //  own horizontal drag), and what this page already does one column over for
    //  the wavetable's frame.
    //
    //  The drawing follows WaveFrameBar so the two columns read as one widget in
    //  two places. The value is continuous rather than a frame index, so there
    //  is no frames/frame pair here - one normalised position, read from the
    //  parameter's own range.
    class ParamBarCell : public juce::Component,
                         public SyncCell,
                         public moddrag::ModDropTarget,
                         public juce::SettableTooltipClient
    {
    public:
        ParamBarCell (ErraSynthAudioProcessor& p, std::string param,
                      ostheme::ThemeColour accent, juce::String label)
            : moddrag::ModDropTarget (p, *this, param, accent),
              proc_ (p), param_ (std::move (param)),
              accent_ (accent), label_ (std::move (label))
        {
            setInterceptsMouseClicks (true, false);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            setTooltip (label_ + " - drag to sweep the range");
        }

        void syncFromEngine() override
        {
            //  The value follows the engine by repaint alone (paint reads it),
            //  but the connections have to be fetched: they arrive from a drop,
            //  from a preset, from the matrix, and from the knob's own menu, and
            //  none of those tell this bar.
            syncConnections();
            repaint();
        }

        void syncConnections()
        {
            std::vector<moddrag::ModConnection> now;
            for (const auto& link : proc_.modulationLinks())
            {
                if (link.destination != param_)
                    continue;
                now.push_back ({ link.slot, link.source,
                                 moddrag::colourForSource (link.source), link.amount,
                                 link.bipolar, link.bypassed });
            }

            if (now == connections_)
                return;

            connections_ = std::move (now);
            if (grabIndex_ >= (int) connections_.size())
                grabIndex_ = -1;
            repaint();
        }

        //  The merged FILTER column swaps its tab between filter 1 and filter 2,
        //  and both of them have a cutoff - so the bar is one control whose
        //  parameter moves with the tab, not two controls taking turns. The drop
        //  target has to move with it, or a modulator dropped here lands on the
        //  filter that is no longer on screen.
        void setParam (std::string p)
        {
            if (p == param_)
                return;
            param_ = std::move (p);
            setDestination (param_);
            syncConnections();
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kTextBg);
            g.fillRoundedRectangle (full, 2.5f);
            g.setColour (osui::kBody.withAlpha (0.45f));
            g.drawRoundedRectangle (full, 2.5f, 1.0f);

            auto track = full.reduced (4.0f, 3.0f);
            g.setColour (osui::kBody.withAlpha (0.20f));
            g.fillRoundedRectangle (track, 1.5f);

            const float t = normalised();

            //  The lit "passes up to here" fill is gone, and it is worth saying
            //  why rather than leaving its absence to be rediscovered: the track
            //  now carries the modulation band, and a lit fill from the left
            //  edge to the handle is a second translucent wash on the same six
            //  pixels. Two washes, one meaning "the value" and one "the range",
            //  is exactly the reading the band needs to be unambiguous about -
            //  and the curve directly above already says what passes.
            //
            //  What is left is what a bar needs: a track, where the value sits
            //  (the handle), and what is pulling it (the band).

            //  What is driving the cutoff: a wide band inside the track, from
            //  the dialled value to where the modulator pulls it - the same
            //  drawing the wavetable's frame bar makes one column over, so the
            //  row's two bars speak one language.
            moddrag::paintModBands (g, track, connections_, (double) normalisedBase());

            const float hw = 9.0f;
            const float cx = track.getX() + t * track.getWidth();
            juce::Colour ink = accent_;
            if (isMouseOver() || dragging_)
                ink = ink.brighter (0.18f);
            g.setColour (ink);
            g.fillRoundedRectangle (juce::Rectangle<float> (
                cx - hw * 0.5f, track.getY() - 1.0f, hw, track.getHeight() + 2.0f), 2.0f);

            g.setFont (osui::uifont::font (11.0f));
            const auto textArea = full.reduced (8.0f, 0.0f);
            //  The label has to survive sitting on a modulation band: it is the
            //  one place a coloured wash passes under text, and 0.80 of body ink
            //  was picked when the only thing under it was the bar's own tint.
            g.setColour (osui::kHeadingText.withAlpha (0.90f));
            g.drawText (label_, textArea, juce::Justification::centredLeft, false);
            g.setColour (osui::kBody.withAlpha (0.95f));
            g.drawText (readout(), textArea, juce::Justification::centredRight, false);

            //  "You can drop here", the mark every dial paints: a bar that
            //  accepts a modulator has to look like it does while the source is
            //  in the air over it.
            moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabIndex_ = -1;
            press_.begin (e.position);

            //  On a band the gesture is ambiguous - horizontal is the cutoff,
            //  vertical is how deep the modulator is - so nothing is written
            //  until the hand moves (see moddrag::BarPress). A press that never
            //  moves is a click, and a click sets the cutoff.
            if (bandAt (e.position) >= 0)
            {
                pendingBand_ = true;
                repaint();
                return;
            }

            pendingBand_ = false;
            dragging_ = true;
            apply (e.position);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (pendingBand_)
            {
                const auto intent = press_.resolve (e.position);
                if (intent == moddrag::BarPress::Intent::pending)
                    return;

                pendingBand_ = false;
                if (intent == moddrag::BarPress::Intent::amount)
                {
                    grabIndex_ = bandAt (press_.origin);
                    if (grabIndex_ >= 0)
                    {
                        grabStart_  = connections_[(size_t) grabIndex_].amount;
                        grabAmount_ = grabStart_;
                    }
                }
                else
                {
                    dragging_ = true;
                    apply (press_.origin);
                }
            }

            if (grabIndex_ >= 0)
            {
                //  Up is deeper; 100px is one whole unit of amount, the dial
                //  collar's own sensitivity.
                const double amount = juce::jlimit (-1.0, 1.0, grabStart_
                                                    - e.getDistanceFromDragStartY() / 100.0);
                if (std::abs (amount - grabAmount_) > 1.0e-4)
                {
                    grabAmount_ = amount;
                    connections_[(size_t) grabIndex_].amount = amount;
                    setAmount (connections_[(size_t) grabIndex_].slot, amount, false);
                    repaint();
                }
                return;
            }

            apply (e.position);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (pendingBand_)
            {
                pendingBand_ = false;
                apply (e.position);
            }

            if (grabIndex_ >= 0)
            {
                setAmount (connections_[(size_t) grabIndex_].slot, grabAmount_, true);
                grabIndex_ = -1;
            }

            dragging_ = false;
            repaint();
        }

        void mouseMove (const juce::MouseEvent& e) override { updateCursor (e.position); }
        void mouseEnter (const juce::MouseEvent& e) override { updateCursor (e.position); repaint(); }
        void mouseExit (const juce::MouseEvent&) override
        {
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            repaint();
        }

        //  Which band a press takes hold of, or -1. The band is a range on the
        //  only axis this bar has, so a press is aimed at it by where it falls
        //  along the travel.
        int bandAt (juce::Point<float> p) const
        {
            if (connections_.empty())
                return -1;

            auto track = getLocalBounds().toFloat().reduced (0.5f).reduced (4.0f, 3.0f);
            if (! track.contains (p) || track.getWidth() <= 2.0f)
                return -1;

            const float at = juce::jlimit (0.0f, 1.0f, (p.x - track.getX()) / track.getWidth());
            const float anchor = normalisedBase();

            for (int i = 0; i < (int) connections_.size(); ++i)
            {
                const auto& c = connections_[(size_t) i];
                if (c.bypassed)
                    continue;

                const auto ring = moddrag::makeModRing (c.colour, (double) anchor,
                                                        c.amount, c.bipolar, false);
                if (at >= juce::jmin (ring.from, ring.to) - 0.02f
                    && at <= juce::jmax (ring.from, ring.to) + 0.02f)
                    return i;
            }

            return -1;
        }

        void updateCursor (juce::Point<float> p)
        {
            setMouseCursor (bandAt (p) >= 0 ? juce::MouseCursor::UpDownResizeCursor
                                            : juce::MouseCursor::LeftRightResizeCursor);
        }

    private:
        struct Range { float lo = 0.0f, hi = 1.0f; };

        Range range() const
        {
            Range r;
            if (const auto* d = detailsFor (param_))
            {
                r.lo = (float) d->min;
                r.hi = (float) d->max;
            }
            if (r.hi <= r.lo)
                r.hi = r.lo + 1.0f;
            return r;
        }

        float normalised() const
        {
            const auto r = range();
            return juce::jlimit (0.0f, 1.0f, (shownValue() - r.lo) / (r.hi - r.lo));
        }

        //  Where a connection's band starts: the value the user dialled, not
        //  where a modulator has pushed it this instant. A band measured from
        //  the moving value would chase itself along the bar - the same rule the
        //  dial's collar follows (KnobCell::paintOverChildren).
        float normalisedBase() const
        {
            const auto r = range();
            return juce::jlimit (0.0f, 1.0f,
                                 (engineRawValue (proc_, param_) - r.lo) / (r.hi - r.lo));
        }

        //  What the bar is showing: the parameter plus whatever is moving it -
        //  the same number the CUTOFF dial below shows.
        //
        //  `engineRawValue` was the parameter alone. That is enough to follow a
        //  hand on the bar and a preset load, and it is why dragging the bar
        //  moved the dial but the dial never moved the bar: a modulator (or a
        //  host automation taken in as one) changes what the control is *worth*
        //  without changing the value stored in it, and the dial reads the worth
        //  (ControlKnob::syncFromEngine, engineDrivenValue) while the bar read
        //  the store. WaveFrameBar made the same move for the wavetable's frame
        //  axis, for the same reason.
        //
        //  While a hand is on the bar the base value is shown: the user is
        //  setting it, not watching it, and a bar that jumps back to the
        //  modulated value under the finger cannot be aimed.
        float shownValue() const
        {
            const float raw = engineRawValue (proc_, param_);
            if (isMouseButtonDown())
                return raw;
            return engineDrivenValue (proc_, param_, raw);
        }

        juce::String readout() const
        {
            const auto r = range();
            const float v = shownValue();
            //  A cutoff is a MIDI note. Anything else this bar might be asked to
            //  show is 0..1, and a Hz reading on that would be a lie.
            if (r.hi <= 1.5f)
                return juce::String (juce::roundToInt (v * 100.0f)) + "%";

            const float hz = 440.0f * std::pow (2.0f, (v - 69.0f) / 12.0f);
            return hz >= 1000.0f ? juce::String (hz / 1000.0f, 2) + " kHz"
                                 : juce::String (hz, 1) + " Hz";
        }

        void apply (juce::Point<float> p)
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            auto track = full.reduced (4.0f, 3.0f);
            if (track.getWidth() <= 2.0f)
                return;

            const float t = juce::jlimit (0.0f, 1.0f,
                                          (p.x - track.getX()) / track.getWidth());
            const auto r = range();
            proc_.setControlValue (param_, r.lo + t * (r.hi - r.lo));
            repaint();
        }

        ErraSynthAudioProcessor& proc_;
        std::string param_;
        ostheme::ThemeColour accent_;
        juce::String label_;

        //  The connections on this cutoff, and the one a drag has hold of.
        std::vector<moddrag::ModConnection> connections_;
        int grabIndex_ = -1;
        double grabStart_ = 0.0;
        double grabAmount_ = 0.0;

        //  A press that landed on a band, held until the hand says which axis it
        //  means (see moddrag::BarPress).
        moddrag::BarPress press_;
        bool pendingBand_ = false;
        bool dragging_ = false;
    };

    class WaveFrameBar : public juce::Component,
                         public SyncCell,
                         public moddrag::ModDropTarget,
                         public juce::SettableTooltipClient
    {
    public:
        WaveFrameBar (ErraSynthAudioProcessor& p, std::string param)
            : moddrag::ModDropTarget (p, *this, param, kAccentOsc.base),
              proc_ (p), param_ (std::move (param))
        {
            //  A drop target like every dial on the page: the frame parameter is
            //  a modulation destination in the engine, and the bar is the only
            //  thing on screen that shows it. Not being one is why a source
            //  dropped on the wavetable had nowhere to land.
            setInterceptsMouseClicks (true, false);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setTooltip ("Wavetable position - drag to pick a frame");
        }

        // Vertical is where this started: Vital hangs its frame slider down the
        // right edge of a wide oscillator, so the travel is the picture's full
        // height. Our oscillator is a narrow column, and a vertical bar there
        // eats width *and* runs the whole column for no reason - the frame axis
        // is a horizontal thing, one frame after another in time. Laid under the
        // picture as a horizontal bar it stops competing with the knobs for room
        // and reads as the axis it is.
        void setHorizontal (bool on)
        {
            if (on == horizontal_)
                return;
            horizontal_ = on;
            setMouseCursor (on ? juce::MouseCursor::LeftRightResizeCursor
                               : juce::MouseCursor::UpDownResizeCursor);
            repaint();
        }

        // frames == 0 means "nothing to show": the bar draws inert.
        void setState (int frames, int frame)
        {
            if (frames == frames_ && frame == frame_)
                return;
            frames_ = frames;
            frame_ = frame;
            repaint();
        }

        void syncFromEngine() override
        {
            //  The frame itself arrives through setState() from the picture that
            //  owns it; what this poll adds is the connections.
            syncConnections();
        }

        void syncConnections()
        {
            std::vector<moddrag::ModConnection> now;
            for (const auto& link : proc_.modulationLinks())
            {
                if (link.destination != param_)
                    continue;
                now.push_back ({ link.slot, link.source,
                                 moddrag::colourForSource (link.source), link.amount,
                                 link.bipolar, link.bypassed });
            }

            if (now == connections_)
                return;

            connections_ = std::move (now);
            if (grabIndex_ >= (int) connections_.size())
                grabIndex_ = -1;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kTextBg);
            g.fillRoundedRectangle (full, 2.5f);
            g.setColour (osui::kBody.withAlpha (0.45f));
            g.drawRoundedRectangle (full, 2.5f, 1.0f);

            //  One track, the whole height of the bar, on the same inset the
            //  cutoff bar uses - so the two read as one control in two colours.
            //
            //  It used to be 14px of bar plus an 8px "modulation lane" beneath
            //  it, for a 22px component. When kFrameBarH became 18 the lane was
            //  left outside the bounds and the band was clipped to a 2px rule
            //  under the bar; that thin line was the leftover of an old
            //  geometry, not a decision about how a modulation should look.
            auto track = horizontal_ ? full.reduced (4.0f, 3.0f) : full.reduced (3.0f, 4.0f);

            // A one-frame table is the case this guards: the bar has a table
            // and room, but nothing to say - a fixed handle parked at the top
            // reads as "the position is 100%", which is a claim about a value
            // that cannot move. None of the three states get a handle; only a
            // table with two or more frames gets the real one below.
            const float travel = horizontal_ ? track.getWidth() : track.getHeight();
            if (frames_ <= 1 || travel <= 2.0f)
            {
                // No table, a single frame, or no room: a dim slot rather than
                // a bar that would claim a position it cannot honour.
                g.setColour (osui::kBody.withAlpha (0.18f));
                g.fillRoundedRectangle (track, 1.5f);

                //  The name is the one part of the bar that survives having no
                //  table: an oscillator with a single-frame table still has a
                //  frame axis, and a dim slot with nothing written on it is
                //  indistinguishable from a spacer. This is the branch that was
                //  being asked about - a one-frame table showed an empty slot.
                paintLabel (g);
                return;
            }

            g.setColour (osui::kBody.withAlpha (0.22f));
            g.fillRoundedRectangle (track, 1.5f);

            // The handle is a fixed-thickness block whose *centre* rides the
            // frame position, so the top of the travel is the top frame rather
            // than the top frame plus half a handle. frames_ >= 2 is guaranteed
            // by the guard above.
            const float t = juce::jlimit (0.0f, 1.0f, (float) frame_ / (float) (frames_ - 1));

            //  What is driving the frame, as a wide band inside the track: the
            //  interval the modulator pulls it through, drawn under the handle.
            //  Nothing at all when nothing is connected - see paintModBands.
            //
            //  Anchored on the dialled frame, not on where the modulator has it
            //  this instant. `t` is the live position, and a band measured from
            //  it slides along with the modulator - the range stays right, the
            //  whole strip crawls, which is the one thing a range readout must
            //  not do. The dial's collar has always been anchored this way
            //  (KnobCell::paintOverChildren); the cutoff bar was given the same
            //  rule, and this bar was the one still following the live value.
            moddrag::paintModBands (g, track, connections_, (double) bandAnchor());

            g.setColour (hover_ || dragging_ ? kAccentOsc.base.brighter (0.25f)
                                             : kAccentOsc.base);
            if (horizontal_)
            {
                //  The cutoff bar's handle, to the pixel: 9 wide, two px past
                //  the track at each end, 2px corners. Two bars on one row of
                //  the train are the same control in two colours, so they had
                //  better hold the same handle.
                constexpr float hw = 9.0f;
                const float cx = track.getX() + t * track.getWidth();
                g.fillRoundedRectangle (juce::Rectangle<float> (
                    cx - hw * 0.5f, track.getY() - 1.0f, hw, track.getHeight() + 2.0f), 2.0f);
            }
            else
            {
                const float hh = juce::jlimit (5.0f, 10.0f, track.getHeight() * 0.16f);
                const float cy = track.getBottom() - t * track.getHeight();
                g.fillRoundedRectangle (juce::Rectangle<float> (
                    track.getX() - 1.0f, cy - hh * 0.5f,
                    track.getWidth() + 2.0f, hh), 2.0f);
            }

            //  The bar's name, over the handle: at the bottom of the travel the
            //  handle sits exactly where the "W" starts, and a label that goes
            //  underneath it is one you have to re-read every time the frame
            //  moves. Same order as the cutoff bar.
            paintLabel (g);

            //  "You can drop here": the mark ModDropTarget offers, which every
            //  dial paints and this bar did not - so a source dragged over it
            //  landed while looking like it would not.
            moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
        }

        // The frame the drag is on. The bar's own rectangle is the travel: a
        // press anywhere on the track jumps there, then a drag tracks the
        // pointer - the behaviour every position bar has.
        void mouseDown (const juce::MouseEvent& e) override
        {
            //  A press on a band might be the depth gesture (vertical) or the
            //  frame (horizontal), and the same pixel answers both. Nothing is
            //  written here when a band is under the pointer - see mouseDrag -
            //  and a press that never moves is a click, which sets the frame.
            grabIndex_ = -1;
            press_.begin (e.position);

            if (bandAt (e.position) >= 0)
            {
                pendingBand_ = true;
                repaint();
                return;
            }

            pendingBand_ = false;
            dragging_ = true;
            applyPosition (e.position);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (pendingBand_)
            {
                const auto intent = press_.resolve (e.position);
                if (intent == moddrag::BarPress::Intent::pending)
                    return;

                pendingBand_ = false;
                if (intent == moddrag::BarPress::Intent::amount)
                {
                    grabIndex_ = bandAt (press_.origin);
                    if (grabIndex_ >= 0)
                    {
                        grabStart_  = connections_[(size_t) grabIndex_].amount;
                        grabAmount_ = grabStart_;
                    }
                }
                else
                {
                    //  The hand already travelled far enough to mean the frame:
                    //  start from where it pressed, not from where it is, so the
                    //  handle does not jump by the slop distance.
                    dragging_ = true;
                    applyPosition (press_.origin);
                }
            }

            if (grabIndex_ >= 0)
            {
                //  Up is deeper; 100px is one whole unit of amount, the dial
                //  collar's own sensitivity.
                const double amount = juce::jlimit (-1.0, 1.0, grabStart_
                                                    - e.getDistanceFromDragStartY() / 100.0);
                if (std::abs (amount - grabAmount_) > 1.0e-4)
                {
                    grabAmount_ = amount;
                    connections_[(size_t) grabIndex_].amount = amount;
                    setAmount (connections_[(size_t) grabIndex_].slot, amount, false);
                    repaint();
                }
                return;
            }

            applyPosition (e.position);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (pendingBand_)
            {
                //  A press on a band that never moved is a click on the bar, and
                //  a click on the bar sets the frame - the band sits where the
                //  value already is most of the time, so this is the common
                //  case rather than an edge one.
                pendingBand_ = false;
                applyPosition (e.position);
            }

            if (grabIndex_ >= 0)
            {
                setAmount (connections_[(size_t) grabIndex_].slot, grabAmount_, true);
                grabIndex_ = -1;
            }

            dragging_ = false;
            repaint();
        }

        //  Which band a press takes hold of: by where it falls along the travel,
        //  since a band is a range on that axis and the only thing a hand can
        //  aim at. The collar asks the same question by angle, for the same
        //  reason.
        int bandAt (juce::Point<float> p) const
        {
            if (! horizontal_ || connections_.empty())
                return -1;

            auto track = getLocalBounds().toFloat().reduced (0.5f).reduced (4.0f, 3.0f);
            if (! track.contains (p))
                return -1;

            const float travel = track.getWidth();
            if (travel <= 2.0f)
                return -1;

            const float at = juce::jlimit (0.0f, 1.0f, (p.x - track.getX()) / travel);

            //  The same anchor the band is drawn from: a press has to land on
            //  the pixels the band occupies, and those are the dialled frame's,
            //  not the live one's.
            const double anchor = (double) bandAnchor();

            for (int i = 0; i < (int) connections_.size(); ++i)
            {
                const auto& c = connections_[(size_t) i];
                if (c.bypassed)
                    continue;

                const auto ring = moddrag::makeModRing (c.colour, anchor,
                                                        c.amount, c.bipolar, false);
                if (at >= juce::jmin (ring.from, ring.to) - 0.02f
                    && at <= juce::jmax (ring.from, ring.to) + 0.02f)
                    return i;
            }

            return -1;
        }

        void mouseEnter (const juce::MouseEvent& e) override { hover_ = true; repaint(); updateCursor (e.position); }
        void mouseExit (const juce::MouseEvent&) override { hover_ = false; repaint(); }

        void mouseMove (const juce::MouseEvent& e) override { updateCursor (e.position); }

        //  What a drag here will do, in the cursor: the frame is horizontal, the
        //  modulation band at the foot is vertical (up = deeper). One arrow for
        //  the whole bar said "drag sideways" over the one strip that does not.
        void updateCursor (juce::Point<float> p)
        {
            if (bandAt (p) >= 0)
                setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            else
                setMouseCursor (horizontal_ ? juce::MouseCursor::LeftRightResizeCursor
                                            : juce::MouseCursor::UpDownResizeCursor);
        }

        // Aiming source for the drag tests, and published on every sync rather
        // than from resized() for the reason the name rect is: resized() runs
        // during layout, before the component is on screen. `frames` and
        // `frame` ride along so a test can assert the mapping without a second
        // round trip to the engine.
        void publishRect() const
        {
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("framebar  param " + juce::String (param_)
                                + "  screen " + getScreenBounds().toString()
                                + "  frames " + juce::String (frames_)
                                + "  frame " + juce::String (frame_));
        }

    private:
        //  The bar's name, drawn to the cutoff bar's spec - same 11px, same 8px
        //  inset, same ink - because the two bars are one band across the train
        //  and only one of them was labelled. A handle is a position on an axis
        //  and an axis with no name on it is a slider you have to hover to
        //  identify; the tooltip was the only thing saying "wavetable position".
        //
        //  Horizontal only: the vertical form is the Vital layout this started
        //  as, and a name across a narrow upright bar would be clipped by its
        //  own width.
        void paintLabel (juce::Graphics& g) const
        {
            if (! horizontal_)
                return;

            g.setFont (osui::uifont::font (11.0f));
            g.setColour (osui::kHeadingText.withAlpha (0.90f));
            g.drawText ("WT POS",
                        getLocalBounds().toFloat().reduced (0.5f).reduced (8.0f, 0.0f),
                        juce::Justification::centredLeft, false);
        }

        //  Where a connection's band starts: the frame the user dialled, not the
        //  one a modulator has moved it to this instant.
        //
        //  The parameter holds the frame index directly (applyPosition writes it
        //  as a whole number, and the table's count says how many there are), so
        //  the raw value divides by the same travel the handle does. A band
        //  measured from the live frame slides along with the modulator - the
        //  range is right, the strip crawls, and a range that moves is not a
        //  range. The cutoff bar and the dial collars have always been anchored
        //  on the base value; this was the one left out.
        float bandAnchor() const
        {
            if (frames_ <= 1)
                return 0.0f;
            return juce::jlimit (0.0f, 1.0f,
                                 engineRawValue (proc_, param_) / (float) (frames_ - 1));
        }

        void applyPosition (juce::Point<float> p)
        {
            if (frames_ <= 0)
                return;

            // The same track the paint uses, so the handle lands under the
            // pointer instead of a few pixels off it.
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            auto track = horizontal_ ? full.reduced (4.0f, 3.0f) : full.reduced (3.0f, 4.0f);

            float t;
            if (horizontal_)
            {
                if (track.getWidth() <= 2.0f)
                    return;
                t = (p.x - track.getX()) / track.getWidth();
            }
            else
            {
                if (track.getHeight() <= 2.0f)
                    return;
                // Bottom of the track is frame 0, so the frame axis runs upward.
                t = (track.getBottom() - p.y) / track.getHeight();
            }
            t = juce::jlimit (0.0f, 1.0f, t);

            // One bar pixel is one frame at most: the value written is a whole
            // frame index, and the engine's own 0..256 range is scaled from the
            // count the table actually has. Rounding here (rather than letting
            // the parameter hold a fraction) is what makes the bar discrete.
            const int frame = juce::jlimit (0, frames_ - 1,
                                            juce::roundToInt (t * (float) (frames_ - 1)));

            frame_ = frame;
            proc_.setControlValue (param_, (vital::mono_float) frame);
            repaint();
        }

        ErraSynthAudioProcessor& proc_;
        std::string param_;
        int frames_ = 0;
        int frame_ = 0;
        bool hover_ = false;
        bool dragging_ = false;
        bool horizontal_ = false;

        //  The connections driving this frame, and which one a drag has hold of
        //  (-1 = none, in which case the drag is the frame's own).
        std::vector<moddrag::ModConnection> connections_;
        int grabIndex_ = -1;
        double grabStart_ = 0.0;
        double grabAmount_ = 0.0;

        //  A press that landed on a band: held until the hand says which axis it
        //  means (see moddrag::BarPress).
        moddrag::BarPress press_;
        bool pendingBand_ = false;
    };

    // ========================================================================
    //  Wavetable waveform.
    //  Engine-side this is a table of up to 256 frames of 2048 samples; the
    //  "wave frame" parameter picks the frame, and dragging the picture moves
    //  it - the gesture Serum and Vital both use.
    // ========================================================================
    class WaveView : public EngineView,
                     public juce::FileDragAndDropTarget
    {
    public:
        WaveView (ErraSynthAudioProcessor& p, int oscNumber)
            : EngineView (p, kAccentOsc),
              osc_ (oscNumber),
              frameParam_ ("osc_" + std::to_string (oscNumber) + "_wave_frame"),
              viewParam_ ("osc_" + std::to_string (oscNumber) + "_view_2d")
        {
            // `true, false` would let this component swallow every press and
            // leave the children - the selector bar and the view badge - dead.
            // The second flag is "children may be clicked", so it has to be on
            // for them; the waveform's own scrub still works because a press
            // that misses both children lands here as before.
            setInterceptsMouseClicks (true, true);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            setTooltip ("Drag left and right to scrub the wavetable frame; "
                        "click the badge to change the view; "
                        "right-click the picture for the table menu");
            addAndMakeVisible (bar_);
            bar_.onPrev = [this] { step (-1); };
            bar_.onNext = [this] { step (1); };
            bar_.onBrowse = [this] { browse(); };
            addAndMakeVisible (dimension_);
            dimension_.onClick = [this] { cycleView(); };

            // ---- O-3: Text to Wavetable ---------------------------------
            //  The entry point is the picture's own right-click menu; the field
            //  it opens is the overlay declared below, shown on demand and gone
            //  again as soon as the sentence is committed. See TtwtPrompt for
            //  why it is not a permanent strip.
            //
            //  Vital's oscillator carries the same field on its wavetable
            //  picture: type a sentence and press return, and the sentence
            //  becomes a table (oscillator_section.cpp:1050-1077). That
            //  implementation asks a server for the rendered waveform, and the
            //  server's URL prefix and Firebase credentials are empty strings
            //  *upstream* (oscillator_section.cpp:137, authentication.h:59-61) -
            //  so as shipped, its field can only ever answer "Error rendering
            //  speech. Check internet connection". This is the same feature
            //  without the network: the speech engine Windows already ships
            //  renders the sentence, and the table is built by
            //  initFromAudioFile(..., kTtwt, ...) - the very call the drop
            //  gesture above already uses for a vocoded file. Half of Vital's
            //  TTWT was always local; this is that half with a local front end.
            addChildComponent (prompt_);
            prompt_.onCommit = [this] (const juce::String& sentence)
                               { synthesizeSentence (sentence); };

            // The selector bar is the only strip now, so it alone is what the
            // caption has to clear to sit under the right picture
            // (EngineView::paint honours this).
            topInset_ = kBarH + 2;
            syncFromEngine();
        }

        // ---- the name bar can live on the column's name row ----------------
        //  The bar used to take a strip off the top of the picture: 17px of the
        //  box, on a line of its own, above a generator whose name was already
        //  written 26px higher on the column's name row. Two rows saying the
        //  same kind of thing, and the picture paid for both.
        //
        //  handOffNameBar() moves the bar to a host that lays it out itself -
        //  the column, on the same line as the module's name chip. The bar stays
        //  THIS object's member (the host is destroyed with this view, so the
        //  lifetime is unchanged); only its parent and its rectangle move. The
        //  picture then starts at the top of the box and every pixel the bar
        //  used to take is the waveform's.
        WavetableBar& nameBar() { return bar_; }

        void handOffNameBar (juce::Component& host)
        {
            if (barHandedOff_)
                return;

            removeChildComponent (&bar_);
            // addAndMakeVisible, not addChildComponent: the bar was visible as
            // this view's child and a reparent must not blink it out.
            host.addAndMakeVisible (bar_);
            barHandedOff_ = true;

            // The caption line was pushed down past the bar; with the bar gone
            // it belongs back at the top of the box.
            topInset_ = 0;

            resized();
            repaint();
        }

        bool nameBarHandedOff() const { return barHandedOff_; }

        //  Drop the cached picture so the next syncFromEngine() re-reads the
        //  table, whatever the engine's own table version says.
        //
        //  That version is the whole reason this exists. `setNumFrames` is the
        //  only thing that bumps it (wavetable.cpp:38-52) and it returns early
        //  when the frame count has not changed - so a table edited *in place*
        //  keeps its old version forever. Every guard below compares
        //  (frame, frames, version, name), and on a one-frame table an edit
        //  changes none of the four: the editor rewrites the wave, closes, and
        //  the column underneath keeps showing the wave from before it opened.
        //  The editor knows it edited, so it says so through this - see
        //  ErraSynthEditor::closeWavetablePage.
        void invalidateTablePicture()
        {
            shownFrame_ = -1;
            shownFrames_ = -1;
            shownVersion_ = -1;
            shownName_ = juce::String();
            repaint();
        }

        void syncFromEngine() override
        {
            // First, before any early return: a test aiming at the name pill
            // needs its rectangle on every sync, including the single-frame
            // tables and the SP path that return below.
            bar_.publishNameRect();

            // The view mode is read first, before any early return: which
            // picture gets drawn is a property of the control, not of the
            // table, and it has to be picked up on a preset load even on the
            // (very common) single-frame table the returns below would
            // otherwise swallow. `osc_N_view_2d` is the very parameter
            // Vital's own view switch writes - 0 = 3D, 1 = 2D, 2 = SP/spectrum
            // (kWavetableDimensionNames) - so a preset authored in Vital
            // arrives with the picture it was saved with.
            const int mode = juce::jlimit (0, 2, juce::roundToInt (engineRawValue (proc_, viewParam_)));
            if (mode != viewMode_)
            {
                viewMode_ = mode;
                // The 3D projection reprojects every frame into the table's own
                // frame count, so the cache below has to be invalidated - a
                // table that never changes frame would otherwise keep the 2D
                // single-frame cache forever.
                shownFrame_ = -1;
                shownFrames_ = -1;
                shownVersion_ = -1;
                shownName_ = juce::String();
                dimension_.setLabel (dimensionName (viewMode_));
                repaint();
            }

            // There is no play sweep here. A wavetable has no time axis of its
            // own - one 1.6 s cursor sliding across the picture said "the engine
            // is sounding" and nothing else, and it read as a scrub handle the
            // reader could not grab. Vital's own wavetable picture has no such
            // line, and the frame axis is already carried by the position bar
            // underneath. The envelope and LFO views keep their cursors: those
            // pictures *do* have a time axis.

            auto* table = proc_.engine().getWavetable (osc_ - 1);
            if (table == nullptr)
            {
                barFrames_ = 0;
                barFrame_ = 0;
                return;
            }

            const auto* data = table->getAllData();
            const int frames = (data != nullptr) ? data->num_frames : 0;
            if (frames <= 0)
            {
                barFrames_ = 0;
                barFrame_ = 0;
                return;
            }

            // The frame a modulator has moved it to, not the one the control
            // holds. An LFO hung on osc_1_wave_frame never changes the parameter
            // - it changes the value the engine reads - so a picture driven by
            // the raw value sits perfectly still while the oscillator sweeps
            // through the table. The engine keeps that modulated value as a
            // readout per control; this is the same source Vital's own EQ and
            // envelope pictures follow their modulators from.
            //
            // Read before the SP branch because both the spectrum and the
            // position bar hang off the same frame, and the bar has to follow a
            // modulator in every view - not only the two waveform ones.
            const float rawFrame = engineRawValue (proc_, frameParam_);
            const float frameValue = engineDrivenValue (proc_, frameParam_, rawFrame);

            const int frame = juce::jlimit (0, frames - 1, juce::roundToInt (frameValue));
            barFrames_ = frames;
            barFrame_ = frame;

            // ---- SP: the spectrum is the whole picture ---------------------
            //  Spectrum view draws every harmonic of the current frame, not a
            //  slice through them, so it loads the harmonic set and returns.
            if (viewMode_ == kSpectrum)
            {
                syncSpectrum (table, frames);
                return;
            }

            const int version = table->getVersion();
            const juce::String tableName = juce::String (table->getName()).trim();

            // The trail goes **before** the early return, and it fires on the
            // driven value moving as well as on the frame index moving. On a
            // single-frame table - which is what the engine starts with - the
            // index is pinned to 0 forever, so a trace that only recorded the
            // picture would never say whether the modulator was being followed
            // at all, and the question would look unanswerable rather than
            // answered. `driven` against `raw` is the whole of it: equal means
            // nothing is attached, different means the picture is reading what
            // the audio thread reads. A bar load changes none of those - same
            // frame 0, same value - so a new table's name (and its frame
            // count) fire the line too, which is what makes a load visible
            // to the tests at all. `raw` is part of the guard as well: while
            // the driven readout was broken it sat at 0 through every write,
            // so a guard that watched only the driven value emitted one line
            // and then went silent - the trace could not show the desync it
            // was there to catch. The name is last: it can hold spaces.
            if (moddrag::traceEnabled() && isShowing()
                && (frame != tracedFrame_ || frameValue != tracedValue_
                    || rawFrame != tracedRaw_
                    || frames != tracedFrames_ || tableName != tracedName_
                    || viewMode_ != tracedView_))
            {
                tracedFrame_ = frame;
                tracedValue_ = frameValue;
                tracedRaw_ = rawFrame;
                tracedFrames_ = frames;
                tracedName_ = tableName;
                tracedView_ = viewMode_;
                moddrag::trace ("wave " + juce::String (frameParam_)
                                + "  screen " + getScreenBounds().toString()
                                + "  shown " + juce::String (frame)
                                + "  driven " + juce::String (frameValue, 4)
                                + "  raw " + juce::String (rawFrame, 4)
                                + "  readout " + juce::String (proc_.drivenReadoutState (frameParam_))
                                + "  frames " + juce::String (frames)
                                + "  view " + dimensionName (viewMode_)
                                + "  table " + tableName);
            }

            // The frame number alone is not enough: loading a preset can put
            // different waveform data behind the same frame and frame count.
            // The engine bumps a version whenever the table is rebuilt - and the
            // name is compared too, because one 256-frame table swapping for
            // another would otherwise leave the caption naming the old file.
            if (frame == shownFrame_ && frames == shownFrames_ && version == shownVersion_
                && tableName == shownName_)
                return;

            // 3D draws every frame of the table at once - that is the whole
            // point of the picture - so it caches the lot; 2D caches the one
            // frame the control points at. A 256-frame table is 256 x 2048
            // floats, but they are read under the engine's own read discipline
            // (message thread, same as the single-frame read) and the cache is
            // only rebuilt when the version or the mode actually changed.
            if (viewMode_ == kThreeD)
            {
                allFrames_.assign ((size_t) frames, std::vector<float>());
                for (int f = 0; f < frames; ++f)
                {
                    const vital::mono_float* b = table->getBuffer (f);
                    if (b == nullptr)
                        continue;
                    allFrames_[(size_t) f].assign (b, b + (size_t) vital::Wavetable::kWaveformSize);
                }
                wave_.clear();
            }
            else
            {
                const vital::mono_float* buffer = table->getBuffer (frame);
                if (buffer == nullptr)
                    return;

                wave_.assign (buffer, buffer + (size_t) vital::Wavetable::kWaveformSize);
                allFrames_.clear();
            }

            shownFrame_ = frame;
            shownFrames_ = frames;
            shownVersion_ = version;
            shownName_ = tableName;

            // The selector bar owns the name (and can load from the library
            // with it), so the caption carries only the position. A one-frame
            // table says nothing at all rather than "SINGLE FRAME": the bar
            // already shows the name, a single frame has no position to report,
            // and an 11px line reading the obvious was costing the picture a
            // line of its own height to say it. An empty caption collapses the
            // strip (see EngineView::resized) and the waveform takes it back.
            const juce::String position = frames > 1
                ? "FRAME " + juce::String (frame + 1) + " / " + juce::String (frames)
                : juce::String();
            setCaption (position);
            bar_.setWavetableName (tableName.isEmpty() ? "-" : tableName);
            repaint();
        }

        void resized() override
        {
            // The selector bar takes a strip at the top, the caption keeps its
            // own line under it, and the waveform takes what is left. The view
            // badge sits on the plot's bottom-left corner, inside it, so it
            // never steals height from the picture.
            auto r = getLocalBounds().reduced (3);
            //  A column that took the bar over places it on its own name row
            //  (see handOffNameBar); this view must not touch it again - its
            //  bounds would be in the wrong parent's coordinates, and the
            //  picture would keep paying for a strip that is no longer here.
            if (! barHandedOff_)
            {
                bar_.setBounds (r.removeFromTop (kBarH));
                r.removeFromTop (osui::metrics::kGapHair);
            }

            // Only reserve the caption line when there is a caption to draw.
            // A single-frame table leaves it empty, and those 11px go to the
            // picture instead of to a blank strip.
            if (captionVisible_ && caption_.isNotEmpty())
                r.removeFromTop ((int) kCaptionH);

            // The position bar no longer lives here. It was laid under the plot,
            // 12px of the picture's height, and it could not go any lower - the
            // view's own bounds stop above the column's strip band, and that
            // band is where the filter's OSC1..SMP sit. The bar was therefore
            // always a line short of the routing chips it belongs beside. The
            // column owns it now and lays it on that band (ModuleColumn), level
            // with OSC1..SMP across all four columns. The picture takes the 12px
            // back: `plot_` is the whole remaining box, exactly as it was before
            // the bar existed.
            plot_ = r.toFloat();

            // O-3's sentence field covers the picture rather than taking a strip
            // of it: it is visible only while the menu has just asked for it, so
            // it can afford to sit on top of the thing it is about, and the
            // waveform keeps every pixel the rest of the time.
            prompt_.setBounds (plot_.toNearestInt());

            const int bw = 26, bh = 13;
            dimension_.setBounds ((int) plot_.getX() + 2, (int) plot_.getBottom() - bh - 2,
                                  bw, bh);
            // Aiming source, not debugging: the badge is a child button with no
            // layout entry, so nothing else in the trace would tell a test
            // where to click it. Only the *local* rect is published - the
            // component's own screen rect is not settled yet at this point in
            // layout, and pairing a stale origin with this rect put the click
            // 11px off (more than the badge is tall).
            if (moddrag::traceEnabled())
                moddrag::trace ("badge rect  screen " + getScreenBounds().toString()
                                + "  local " + dimension_.getBounds().toString()
                                + "  mode " + dimensionName (viewMode_));
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            // The right button is the table's file menu. Vital puts the same
            // actions on its own wavetable picture (wavetable_3d.cpp:273), and
            // the picture is where the table is - the library menu on the name
            // strip can only reach tables that are already in the library, so
            // without this there is no way to bring one in or take one out.
            if (e.mods.isPopupMenu())
            {
                prompt_.setVisible (false);   // the menu is the next thing on screen
                showTableMenu();
                return;
            }

            // O-3: a press anywhere outside the sentence prompt puts the prompt
            // away, and does only that. The press is aimed at dismissing the
            // thing covering the picture, so letting it ALSO scrub a frame
            // behind the prompt would move the table the user cannot see.
            if (prompt_.isVisible())
            {
                prompt_.setVisible (false);
                return;
            }

            // The second press of a double click is the editor's opening
            // gesture, not another scrub. Without this the frame jumps to
            // wherever that press landed a frame before the editor opens, so a
            // double click near the edge of the picture looks like it moved the
            // wavetable. The first press still scrubs - it has to, a double
            // click starts as a single one and there is no way to know yet.
            if (e.getNumberOfClicks() >= 2)
                return;

            scrubTo ((float) e.position.x);
        }
        void mouseDrag (const juce::MouseEvent& e) override { scrubTo ((float) e.position.x); }

        // Double click opens the wavetable editor. The single click is already
        // spoken for - it scrubs the frame, which is the gesture Serum and
        // Vital both use - so the editor has to take the second one. The
        // argument is the oscillator index, 0-based, the same indexing
        // getWavetableCreator() and getWavetable() use: the view knows its own
        // number and the column above it does not.
        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (onEditRequest != nullptr)
                onEditRequest (osc_ - 1);
        }

        // ---- dropping an audio file on the picture ---------------------------
        //  Vital's wavetable picture is a FileDragAndDropTarget itself
        //  (wavetable_3d.h:129-140), and which *kind* of table you get depends on
        //  where you let go: the top three eighths of the picture splice the file
        //  as it stands, the middle vocodes it, and the bottom three eighths
        //  pitch it (updateDraggingPosition, wavetable_3d.cpp:711-720). Nothing
        //  else in either project offers that gesture - the wavetable editor's
        //  own file-drop handler is a stub that only clears a flag
        //  (WaveSourceEditor::audioFileLoaded, wave_source_editor.cpp:292) - so
        //  without this there is no way to bring a sample into a table except by
        //  the frame-slicing conversion the file menu already does.
        //
        //  The three conversions are not written here: initFromAudioFile()
        //  dispatches to vital's own spliced / vocoded / pitched generators
        //  (wavetable_creator.cpp:195). This decides which one, and feeds it the
        //  samples.
        enum DropZone
        {
            kZoneNone = -1,
            kZoneSplice,
            kZoneVocode,
            kZonePitch
        };

        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            // Only what initFromAudioFile can read as samples. The JSON table
            // formats (.errawt, .vitaltable) are deliberately not accepted here
            // even though loadTable() reads them: this gesture is vital's, and
            // vital hands the file straight to the audio-file path, which would
            // find no samples in a JSON document.
            for (const auto& f : files)
                if (f.endsWithIgnoreCase (".wav") || f.endsWithIgnoreCase (".aif")
                    || f.endsWithIgnoreCase (".aiff") || f.endsWithIgnoreCase (".flac")
                    || f.endsWithIgnoreCase (".ogg"))
                    return true;
            return false;
        }

        void fileDragEnter (const juce::StringArray&, int, int y) override { setDropZone (zoneFor (y)); }
        void fileDragMove  (const juce::StringArray&, int, int y) override { setDropZone (zoneFor (y)); }
        void fileDragExit  (const juce::StringArray&) override { setDropZone (kZoneNone); }

        void filesDropped (const juce::StringArray& files, int, int y) override
        {
            // The band is re-derived from the drop point rather than read from
            // dropZone_: a fileDragExit that never arrived must not be able to
            // leave the wrong conversion armed.
            const int zone = zoneFor (y);
            setDropZone (kZoneNone);

            if (! files.isEmpty())
                importAudioFile (juce::File (files[0]), zone);
        }

        // Measured against the picture, not the component. The selector bar and
        // the caption line sit above plot_, and counting them in would move
        // every boundary up for a drop aimed at the drawn waveform.
        int zoneFor (int y) const
        {
            if (plot_.getHeight() <= 1.0f)
                return kZoneVocode;

            const float rel = juce::jlimit (0.0f, 1.0f,
                                            ((float) y - plot_.getY()) / plot_.getHeight());
            if (rel < 3.0f / 8.0f)
                return kZoneSplice;
            if (rel > 5.0f / 8.0f)
                return kZonePitch;
            return kZoneVocode;
        }

        static const char* zoneName (int zone)
        {
            switch (zone)
            {
                case kZoneSplice: return "wavetable splice";
                case kZonePitch:  return "pitch splice";
                default:          return "vocode";
            }
        }

        void setDropZone (int zone)
        {
            if (zone == dropZone_)
                return;
            dropZone_ = zone;
            repaint();
        }

        void importAudioFile (const juce::File& file, int zone)
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_ - 1);
            if (creator == nullptr)
                return;

            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
            if (reader == nullptr || reader->lengthInSamples <= 0)
                return;

            const auto style = zone == kZoneSplice ? WavetableCreator::kWavetableSplice
                             : zone == kZonePitch  ? WavetableCreator::kPitched
                                                   : WavetableCreator::kVocoded;

            const int numSamples = applySamples (*creator, *reader, style,
                                                 file.getFileNameWithoutExtension());

            if (moddrag::traceEnabled())
                moddrag::trace ("wtdrop  osc " + juce::String (osc_) + "  file "
                                + file.getFileName() + "  zone " + zoneName (zone)
                                + "  samples " + juce::String (numSamples));
        }

        // Hand a reader's samples to the engine's own table generator. The
        // reading and the initFromAudioFile() call itself live in
        // Source/WavetableImport.h, because MATCH's BUILD does the same thing
        // from a different reason; what stays here is only the view's own
        // bookkeeping, which is the part MATCH has no business knowing about.
        int applySamples (WavetableCreator& creator, juce::AudioFormatReader& reader,
                          WavetableCreator::AudioFileLoadStyle style, const juce::String& name)
        {
            const int numSamples = oswt::applyAudioFile (creator, reader, style, name);

            shownVersion_ = -1;
            shownName_ = juce::String();
            syncFromEngine();
            return numSamples;
        }

        // What the frame bar needs, and all it needs. The bar is no longer this
        // view's child - it lives on the column's strip band, on the same line
        // as the filter's routing chips - so the column drives it from these
        // two numbers instead of reaching into the view. Both are the values
        // syncFromEngine() has just written: frames is the table's frame count
        // (0 = nothing to show), frame is the modulator-aware position the
        // picture is actually drawn at, so the bar follows a modulator exactly
        // as the picture does.
        int frameCount() const { return barFrames_; }
        int currentFrame() const { return barFrame_; }

        // Fired on a double click, with this view's oscillator index (0-based).
        // The page that owns the view installs it - see
        // ModuleTrainPage::setWavetableEditHandler - because only the editor
        // knows how to open the wavetable editor and what to open it on.
        std::function<void (int)> onEditRequest;

        // The engine parameter the bar writes when it is dragged. The bar is
        // built by the column and needs the name the view already computed
        // ("osc_N_wave_frame"); handing it out keeps the name in one place
        // instead of the column rebuilding it from the oscillation number.
        const std::string& frameParamForBar() const { return frameParam_; }

    protected:
        // The drop zones, drawn only while a file is over the picture. Vital
        // tints the whole thing and lights one caption; the bands are drawn
        // instead, because a tint says *which* conversion is armed but not where
        // the boundary lies - and the boundary is the whole gesture: a drop
        // twenty pixels lower vocodes instead of splicing.
        void paintOverChildren (juce::Graphics& g) override
        {
            if (dropZone_ < 0 || plot_.isEmpty())
                return;

            const float band = plot_.getHeight() * 3.0f / 8.0f;

            struct Zone
            {
                juce::Rectangle<float> area;
                const char* label;
                int zone;
            };
            const Zone zones[] =
            {
                { plot_.withHeight (band),                              "Wavetable Splice", kZoneSplice },
                { plot_.withTrimmedTop (band).withTrimmedBottom (band), "Vocode",           kZoneVocode },
                { plot_.withTop (plot_.getBottom() - band),             "Pitch Splice",     kZonePitch  },
            };

            g.setColour (osui::kTextBg.withAlpha (0.78f));
            g.fillRect (plot_);

            for (const auto& z : zones)
            {
                const bool hot = z.zone == dropZone_;
                const auto body = z.area.reduced (2.0f);

                g.setColour ((hot ? accent_.base : osui::kBody).withAlpha (hot ? 0.95f : 0.40f));
                g.drawRect (body, hot ? 2.0f : 1.0f);
                g.setFont (osui::uifont::font (hot ? 12.0f : 11.0f, true));
                g.drawText (z.label, body.toNearestInt(), juce::Justification::centred, false);
            }
        }

        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 4.0f || r.getHeight() < 6.0f)
                return;

            switch (viewMode_)
            {
                case kThreeD:   drawWave3d (g, r);    break;
                case kSpectrum: drawSpectrum (g, r);  break;
                case kWave2d:
                default:        drawWave2d (g, r);    break;
            }
        }

    private:
        // ---- the three pictures -------------------------------------------
        //  A direct port of Vital's RenderType trio (kWave3d / kWave2d /
        //  kFrequencyAmplitudes), so the three modes read as the same three
        //  pictures Vital draws rather than as an approximation of them.

        // 2D: the current frame, edge to edge, filled under the curve. Vital's
        // kWave2d is the same single frame but filled, which is the one
        // visible difference from our old always-3D-impostor drawing.
        void drawWave2d (juce::Graphics& g, juce::Rectangle<float> r)
        {
            if (wave_.empty())
                return;

            const float midY = r.getCentreY();
            const float halfH = r.getHeight() * 0.46f;
            const int n = (int) wave_.size();
            const int steps = juce::jmax (2, (int) r.getWidth());

            // The tint goes down first: it is a wash over the whole box that
            // lifts it off the panel, not part of the curve. Doing it after the
            // grid would bury the grid, and doing it after the curve would bury
            // the curve.
            //
            // Under neu it is not drawn at all. The box is already an inset
            // groove, and this wash covers every pixel of it including the rim -
            // so the one thing the groove had to say was erased by the thing
            // meant to sit inside it. That is measurable rather than a matter of
            // taste: the oscillator plate came out (206,217,237) against a card
            // of (216,226,244), a darker box, which is the flat reading and the
            // opposite of a groove.
            if (! neu::on())
            {
                g.setColour (accent_.base.withAlpha (0.10f));
                g.fillRect (r);
            }

            // Amplitude grid over the wash, before the curve, so the picture has
            // a scale to read against instead of floating in an empty box. The
            // 1/2 and 1/4 lines are the ones a reader actually measures with -
            // "+-0.5 is where a saw's midsection lands" - and the axis (below)
            // is the only line that gets full contrast, because it is the axis
            // rather than a graduation.
            for (const float level : { 0.5f, -0.5f, 0.25f, -0.25f })
            {
                const float gy = midY - level * halfH;
                const bool strong = (level > 0.4f || level < -0.4f);
                g.setColour (osui::kBody.withAlpha (strong ? 0.24f : 0.14f));
                g.drawHorizontalLine ((int) gy, r.getX(), r.getRight());
            }

            juce::Path p;
            for (int i = 0; i < steps; ++i)
            {
                const int index = juce::jlimit (0, n - 1, (int) ((int64_t) i * n / steps));
                const float v = juce::jlimit (-1.0f, 1.0f, wave_[(size_t) index]);
                const float x = r.getX() + r.getWidth() * (float) i / (float) (steps - 1);
                const float y = midY - v * halfH;
                if (i == 0)
                    p.startNewSubPath (x, y);
                else
                    p.lineTo (x, y);
            }

            // The fill runs from the curve down to the centre line, the way
            // Vital's fill_center sits, and it doubles up the wash between the
            // curve and the axis - where the displacement actually is - rather
            // than being a second colour. A single alpha at either end of that
            // range read as either an empty frame or a slab.
            juce::Path fill (p);
            fill.lineTo (r.getRight(), midY);
            fill.lineTo (r.getX(), midY);
            fill.closeSubPath();

            g.setColour (accent_.base.withAlpha (neu::areaAlpha (0.22f)));
            g.fillPath (fill);

            // The axis: last of the horizontal lines, and the only one drawn
            // bright, so the curve reads as displacement away from it.
            g.setColour (osui::kBody.withAlpha (0.65f));
            g.drawHorizontalLine ((int) midY, r.getX(), r.getRight());

            g.setColour (accent_.base.withAlpha (0.45f));
            g.strokePath (p, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved));
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved));
        }

        // 3D: every frame drawn back to front, each one displaced along the
        // frame axis, so the set reads as a stack receding into the panel. The
        // way it recedes is two named screen angles - see the projection below.
        void drawWave3d (juce::Graphics& g, juce::Rectangle<float> r)
        {
            if (allFrames_.empty())
                return;

            const int frames = (int) allFrames_.size();

            // ---- the projection ---------------------------------------------
            //  Two **screen** angles, one ratio, and a fit. None of this is
            //  Vital's setDimensionValues() any more, and the reason is that the
            //  angles in it are not the angles you see: this maths is in
            //  normalised units and the caller multiplies by the box's width and
            //  height, so every y is squashed by the aspect ratio. The box is
            //  233x95 (2.45:1) - a constant that reads 15 deg drew a 6 deg line,
            //  and no amount of tuning that constant could say what the picture
            //  would look like. Keeping the two angles in degrees and dividing
            //  the box out here is what makes them mean what they say.
            //
            //    kWaveAngle   the direction each waveform is drawn along.
            //                 + is the right end lower.
            //    kFrameAngle  the direction successive frames advance in - the
            //                 sweep. - is up and to the right.
            //
            //  The two must differ, or there is no surface: when they were equal
            //  (both -6.4) their cross product was exactly zero and the "sheet"
            //  had no area at all - 128 frame lines, every one of them parallel
            //  to the wave it belonged to, which is why it read as a flat band.
            //
            //  kFrameAngle is set so that the sweep reads **left to right**, the
            //  way the frame bar under the picture is dragged: at -26.6 deg it
            //  goes two pixels right for every pixel up. That is not a taste -
            //  the surface needs roughly 24 deg between the two axes to read as a
            //  surface at all (at 12 deg the cross product is down to -0.098 and
            //  it is a band again), and the wave axis has to stay near level or
            //  the waveform itself stops reading (at 26 deg its own baseline
            //  climbs 73px across the box while the amplitude is +-11px, and the
            //  shape turns into texture). Together those put the flattest usable
            //  sweep at about 2:1, which is what this is.
            constexpr float kBoxEdge    = 0.03f;    // kept free on every side
            constexpr float kWaveAngle  = 5.7f;     // degrees; + = right end lower
            constexpr float kFrameAngle = -26.6f;   // degrees; - = recedes up-right
            constexpr float kStackRatio = 0.45f;    // frame axis / wave axis
            //  The waveform's own amplitude. Vital's 0.083 across this box's 95px
            //  is about +-8px for each frame's shape, and the stack of 128 lines
            //  then reads over it instead of with it - the shape is the thing
            //  being looked at, so it gets the room. The 0.037 this adds comes out
            //  of the fit below, not out of the box.
            const float waveHeight = 0.120f;

            const float boxW = juce::jmax (1.0f, r.getWidth());
            const float boxH = juce::jmax (1.0f, r.getHeight());
            const float wa = juce::degreesToRadians (kWaveAngle);
            const float fa = juce::degreesToRadians (kFrameAngle);
            //  One unit step along each axis, in normalised units. The box is
            //  divided out here and multiplied back in by the caller - that is
            //  what keeps these two angles in screen space.
            float waveRangeX  = std::cos (wa) / boxW;
            float waveRangeY  = std::sin (wa) / boxH;
            float frameRangeX = kStackRatio * std::cos (fa) / boxW;
            float frameRangeY = kStackRatio * std::sin (fa) / boxH;

            //  The union of the four corners before scaling, taken from the
            //  corners rather than from assumed signs: either angle could be
            //  changed and the centring below still has to be right.
            const float ux0 = std::min ({ 0.0f, frameRangeX, waveRangeX,
                                          frameRangeX + waveRangeX });
            const float ux1 = std::max ({ 0.0f, frameRangeX, waveRangeX,
                                          frameRangeX + waveRangeX });
            const float uy0 = std::min ({ 0.0f, frameRangeY, waveRangeY,
                                          frameRangeY + waveRangeY });
            const float uy1 = std::max ({ 0.0f, frameRangeY, waveRangeY,
                                          frameRangeY + waveRangeY });

            //  ...and one uniform factor so the sheet lands inside the box with
            //  kBoxEdge free. Uniform, so both angles and the ratio pass through
            //  untouched - it changes the size and nothing else, and it is what
            //  stops a change to the picture's height (kPictureMaxH) from
            //  silently clipping the stack.
            const float fit = juce::jmin ((1.0f - 2.0f * kBoxEdge) / (ux1 - ux0),
                                          (1.0f - 2.0f * kBoxEdge - 2.0f * waveHeight)
                                              / (uy1 - uy0));
            waveRangeX *= fit;  frameRangeX *= fit;
            waveRangeY *= fit;  frameRangeY *= fit;

            //  start_ centres that union.
            const float startX = 0.5f * (1.0f - fit * (ux0 + ux1));
            const float startY = 0.5f * (1.0f - fit * (uy0 + uy1));

            // A frame per pixel of height is plenty; a 256-frame table drawn
            // every pixel would smear into a solid block.
            const int stride = juce::jmax (1, frames / juce::jmax (1, (int) r.getHeight()));

            for (int f = frames - 1; f >= 0; f -= stride)
            {
                const auto& buf = allFrames_[(size_t) f];
                if (buf.empty())
                    continue;

                const float frameT = frames > 1 ? (float) f / (float) (frames - 1) : 0.0f;

                // Each line is drawn in its own colour and faded towards the
                // panel background along its run, which is what gives the stack
                // its depth cue instead of a flat wireframe. Vital swaps between
                // its two wave colours every 16 frames (kColorJump) so the stack
                // reads as bands rather than one solid sheet.
                const bool alternate = ((f / 16) & 1) != 0;
                const juce::Colour line = alternate ? accent_.base.brighter (0.35f)
                                                    : accent_.base;

                juce::Path p;
                const int steps = juce::jmax (2, (int) r.getWidth());
                for (int i = 0; i < steps; ++i)
                {
                    const float waveT = (float) i / (float) (steps - 1);
                    const int index = juce::jlimit (0, (int) buf.size() - 1,
                                                    (int) ((int64_t) i * buf.size() / steps));
                    const float v = juce::jlimit (-1.0f, 1.0f, buf[(size_t) index]);
                    const float yOff = -waveHeight * v;
                    const float x = startX + frameT * frameRangeX + waveT * waveRangeX;
                    const float y = startY + frameT * frameRangeY + waveT * waveRangeY + yOff;
                    const float px = r.getX() + x * r.getWidth();
                    const float py = r.getY() + y * r.getHeight();
                    if (i == 0)
                        p.startNewSubPath (px, py);
                    else
                        p.lineTo (px, py);
                }

                // frame 0 is the FRONT of the stack - it is drawn last, so it
                // lands on top, and it sits at the left where the frame axis
                // starts. So it gets the high alpha and the far frames fade
                // back. Mapping frame 0 to the dim end instead is what made the
                // stack read as a bright wall with a pale near edge.
                const float depth = juce::jmap (1.0f - (float) f / juce::jmax (1.0f, (float) (frames - 1)),
                                                0.0f, 1.0f, 0.30f, 0.95f);
                g.setColour (line.withAlpha (depth));
                g.strokePath (p, juce::PathStrokeType (1.0f));
            }

            // The frame the control points at is the one you are listening to;
            // mark it so the stack is a picture of a position, not a texture.
            //
            // This reads allFrames_, NOT wave_. wave_ is the 2D cache and the
            // 3D branch above clears it: the guard used to be `! wave_.empty()`,
            // which is false on every 3D tick, so the highlight line was written
            // but never once drawn. The data it needs is already here - frame
            // `shownFrame_` of the stack being drawn.
            const int frame = juce::jlimit (0, frames - 1, shownFrame_);
            if (! allFrames_[(size_t) frame].empty())
            {
                const auto& buf = allFrames_[(size_t) frame];
                const float frameT = frames > 1 ? (float) frame / (float) (frames - 1) : 0.0f;
                juce::Path p;
                const int steps = juce::jmax (2, (int) r.getWidth());
                for (int i = 0; i < steps; ++i)
                {
                    const float waveT = (float) i / (float) (steps - 1);
                    const float v = juce::jlimit (-1.0f, 1.0f, buf[(size_t) juce::jlimit (
                        0, (int) buf.size() - 1, (int) ((int64_t) i * buf.size() / steps))]);
                    const float x = startX + frameT * frameRangeX + waveT * waveRangeX;
                    const float y = startY + frameT * frameRangeY + waveT * waveRangeY - waveHeight * v;
                    if (i == 0)
                        p.startNewSubPath (r.getX() + x * r.getWidth(), r.getY() + y * r.getHeight());
                    else
                        p.lineTo (r.getX() + x * r.getWidth(), r.getY() + y * r.getHeight());
                }
                g.setColour (accent_.base.withAlpha (0.30f));
                g.strokePath (p, juce::PathStrokeType (3.4f, juce::PathStrokeType::curved));
                g.setColour (juce::Colours::white.withAlpha (0.92f));
                g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
            }
        }

        // SP: the spectrum envelope of the current frame, drawn the way Vital
        // draws it. Vital's loadSpectrumData (wavetable_3d.cpp:395-449) is not
        // a bar graph of the first N harmonics - it is a log-frequency curve
        // mirrored about the centre line, and the shape only reads correctly
        // when all four of its parts are kept together:
        //
        //   x      exp2(t * (kFrequencyBins - 1)) - t 0..1 maps onto 11
        //          octaves, so the left half is the first few harmonics and
        //          the right half is the noise-like tail. Plotting the bins
        //          linearly instead spends half the width on harmonics 0..63
        //          and turns a saw's 1/n slope into what looks like a wedge.
        //   amp    the FFT magnitudes of the frame, interpolated between the
        //          two bins the log position falls between, and taking the max
        //          of every bin skipped over (so a narrow peak is not missed)
        //   db     magnitudeToDb(amp) + t * kFrequencyBins * 3 - a 3dB per
        //          octave tilt, without which the tail is invisible
        //   y      (db - kMinDb) / kDbRange, mirrored about the centre: the
        //          upper half is drawn from y*center + center and the lower
        //          from -y*center + center, which is what makes it a filled
        //          envelope rather than a row of stems
        void drawSpectrum (juce::Graphics& g, juce::Rectangle<float> r)
        {
            if (spectrum_.size() < 2)
                return;

            const float baseY = r.getCentreY();
            const float halfH = r.getHeight() * 0.5f;
            const int n = (int) spectrum_.size();

            // The envelope outline, upper then lower, as one closed filled
            // path. Points are already normalised to 0..1 by syncSpectrum.
            juce::Path env;
            env.startNewSubPath (r.getX(), baseY - spectrum_[0] * halfH);
            for (int i = 1; i < n; ++i)
            {
                const float x = r.getX() + r.getWidth() * (float) i / (float) (n - 1);
                env.lineTo (x, baseY - spectrum_[(size_t) i] * halfH);
            }
            for (int i = n - 1; i >= 0; --i)
            {
                const float x = r.getX() + r.getWidth() * (float) i / (float) (n - 1);
                env.lineTo (x, baseY + spectrum_[(size_t) i] * halfH);
            }
            env.closeSubPath();

            g.setColour (accent_.base.withAlpha (neu::areaAlpha (0.55f)));
            g.fillPath (env);
            g.setColour (accent_.base);
            g.strokePath (env, juce::PathStrokeType (1.2f));

            // The centre line, the way Vital's renderer draws through zero.
            g.setColour (osui::kBody.withAlpha (0.35f));
            g.drawHorizontalLine ((int) baseY, r.getX(), r.getRight());
        }

        // The engine's own numbers, put through Vital's exact scale. Runs on
        // the message thread with the frame's raw time-domain samples, so the
        // picture cannot disagree with what the oscillator is playing.
        void rebuildSpectrum (const float* samples, int frames)
        {
            static constexpr float kMinDb = -30.0f;
            static constexpr float kMaxDb = 50.0f;
            static constexpr float kDbRange = kMaxDb - kMinDb;
            static constexpr float kDbBoostPerOctave = 3.0f;
            static constexpr int kFrequencyBins = vital::WaveFrame::kWaveformBits;

            if (samples == nullptr || frames <= 0)
            {
                spectrum_.clear();
                return;
            }

            // Exactly WaveFrame::toFrequencyDomain(): the real frame in the
            // low half, zeros in the high half, then vital's own forward
            // transform. Its output is interleaved re/im, so the magnitudes
            // are std::abs() of each complex bin - the same numbers
            // wavetable_3d.cpp reads out of process_frame_.frequency_domain.
            constexpr int kFrameSize = vital::WaveFrame::kWaveformSize;
            constexpr int kFftFloats = 2 * kFrameSize;
            const int numBins = kFrameSize / 2;

            if ((int) fftBuffer_.size() < kFftFloats)
                fftBuffer_.assign ((size_t) kFftFloats, 0.0f);
            std::fill (fftBuffer_.begin(), fftBuffer_.end(), 0.0f);
            for (int i = 0; i < kFrameSize && i < frames; ++i)
                fftBuffer_[(size_t) i] = samples[i];

            vital::FFT<vital::WaveFrame::kWaveformBits>::transform()
                ->transformRealForward (fftBuffer_.data());
            auto* bins = reinterpret_cast<std::complex<float>*> (fftBuffer_.data());

            // One point per pixel in Vital; our plot is never wider than the
            // 156px column, so a fixed, smooth count is enough.
            const float scale = 1.0f / (float) numBins;

            spectrum_.assign ((size_t) kSpectrumPoints, 0.0f);
            int lastBin = 0;
            for (int i = 0; i < kSpectrumPoints; ++i)
            {
                const float t = (float) i / (float) (kSpectrumPoints - 1);
                const float position = std::exp2 (t * (float) (kFrequencyBins - 1));
                const int bin = juce::jlimit (0, numBins - 1, (int) position);
                const float binT = position - (float) bin;

                const float from = std::abs (bins[bin]);
                const float to = std::abs (bins[juce::jmin (numBins - 1, bin + 1)]);
                float amp = vital::utils::interpolate (from, to, binT) * scale;

                // Every bin the log axis jumped over still counts: take the
                // loudest, or a strong harmonic falling between two sample
                // points would vanish from the picture.
                for (int f = lastBin + 1; f < bin; ++f)
                    amp = juce::jmax (std::abs (bins[f]) * scale, amp);
                lastBin = bin;

                const float db = vital::utils::magnitudeToDb (juce::jmax (1.0e-9f, amp))
                                 + t * (float) kFrequencyBins * kDbBoostPerOctave;
                spectrum_[(size_t) i] = juce::jlimit (0.0f, 1.0f, (db - kMinDb) / kDbRange);
            }
        }

        void syncSpectrum (vital::Wavetable* table, int frames)
        {
            // The same frame the caller already worked out, recomputed here so
            // this path stands alone - the caller feeds the position bar before
            // it branches, so the two are deliberately independent and neither
            // can leave the bar behind.
            const float frameValue = engineDrivenValue (proc_, frameParam_,
                                                        engineRawValue (proc_, frameParam_));
            const int frame = juce::jlimit (0, frames - 1, juce::roundToInt (frameValue));
            const int version = table->getVersion();
            const juce::String tableName = juce::String (table->getName()).trim();

            if (frame == shownFrame_ && frames == shownFrames_ && version == shownVersion_
                && tableName == shownName_ && ! spectrum_.empty())
                return;

            // The frame's raw samples, straight from the table the oscillators
            // read. Vital transforms these itself rather than trusting a
            // prepared harmonic array, and it is the only form that does not
            // depend on which frames the engine happens to have pre-computed.
            rebuildSpectrum (table->getBuffer (frame), (int) vital::WaveFrame::kWaveformSize);

            wave_.clear();
            allFrames_.clear();
            shownFrame_ = frame;
            shownFrames_ = frames;
            shownVersion_ = version;
            shownName_ = tableName;

            // Same rule as the waveform path: a single frame has no position to
            // report and the selector bar already shows the name, so the
            // caption goes empty rather than reading "SINGLE FRAME".
            const juce::String position = frames > 1
                ? "FRAME " + juce::String (frame + 1) + " / " + juce::String (frames)
                : juce::String();
            setCaption (position);
            bar_.setWavetableName (tableName.isEmpty() ? "-" : tableName);
            repaint();
        }

        // The badge cycles the mode the way Vital's does: 3D -> SP -> 2D, i.e.
        // decrementing render type, so the first click off the default lands on
        // the spectrum rather than on another waveform view.
        void cycleView()
        {
            const int next = (viewMode_ + kNumViews - 1) % kNumViews;
            proc_.setControlValue (viewParam_, (float) next);
            // Same reason as the scrub path: do not wait for the 20Hz poll to
            // redraw, the badge is under the mouse.
            viewMode_ = -1;
            syncFromEngine();
        }

    private:
        // One table found under one of the roots, with what the menu needs to
        // label it: the library it came from, and where it sits inside it.
        struct TableHit
        {
            juce::File   file;
            juce::String library;   // "ErraSynth" / "Serum" / "Serum 2" / "Vital"
            juce::String rel;       // path inside that root, forward slashes
        };

        // ---- the wavetable library ----------------------------------------
        // Every root the four libraries keep their tables in, walked whole and
        // in the order wavetableRoots() put them in. Built lazily; a load is
        // the engine call the control server's wavetable_load action makes,
        // straight on the message thread (the oscillators read the creator
        // from here, which is why loads never touch the audio thread).
        void scanTables()
        {
            tables_.clear();

            juce::String signature;
            for (const auto& root : ErraSynthAudioProcessor::wavetableRoots())
            {
                signature << root.dir.getFullPathName() << "|" << root.pattern << ";";

                juce::Array<juce::File> found;
                root.dir.findChildFiles (found, juce::File::findFiles, true, root.pattern);

                std::vector<TableHit> here;
                here.reserve ((size_t) found.size());
                for (const auto& f : found)
                    here.push_back ({ f, root.name,
                                      f.getRelativePathFrom (root.dir).replaceCharacter ('\\', '/') });

                // Sorted inside the root, so the arrows visit one library at a
                // time in the order its folders read; the roots keep the order
                // wavetableRoots() gave them.
                std::sort (here.begin(), here.end(),
                           [] (const TableHit& a, const TableHit& b)
                           { return a.rel.compareNatural (b.rel) < 0; });

                tables_.insert (tables_.end(), here.begin(), here.end());
            }

            scanned_ = true;
            scannedRoot_ = signature;
        }

        //  The roots are preferences (SETTINGS' CONTENT row and the three library
        //  rows), so they can move while this bar is alive. A bare scanned_ flag
        //  remembers "I looked once", not "I looked here", and would keep
        //  serving a listing of the folders the previous answer named.
        static juce::String rootSignature()
        {
            juce::String s;
            for (const auto& root : ErraSynthAudioProcessor::wavetableRoots())
                s << root.dir.getFullPathName() << "|" << root.pattern << ";";
            return s;
        }

        void ensureScanned()
        {
            if (scanned_ && scannedRoot_ == rootSignature())
                return;
            scanTables();
        }

        //  Which entry of the list the engine's table came from. The engine only
        //  remembers a name, and two libraries can now hold a table of the same
        //  name, so the file this bar last loaded wins when it is still in the
        //  list and still agrees with that name. A table that arrived from a
        //  preset has no file this bar knows, and falls back to the first name
        //  match - which is the synth's own list, because it is the first root.
        //  -1: no file at all (a preset-embedded table, or the initial one), so
        //  stepping falls in at an end.
        int currentIndex()
        {
            auto* table = proc_.engine().getWavetable (osc_ - 1);
            if (table == nullptr || tables_.empty())
                return -1;

            const juce::String name = juce::String (table->getName()).trim();
            if (name.isEmpty())
                return -1;

            if (loadedFile_.existsAsFile()
                && loadedFile_.getFileNameWithoutExtension() == name)
            {
                const juce::String path = loadedFile_.getFullPathName();
                for (size_t i = 0; i < tables_.size(); ++i)
                    if (tables_[i].file.getFullPathName() == path)
                        return (int) i;
            }

            for (size_t i = 0; i < tables_.size(); ++i)
                if (tables_[i].file.getFileNameWithoutExtension() == name)
                    return (int) i;
            return -1;
        }

        void step (int direction)
        {
            ensureScanned();
            if (tables_.empty())
                return;
            int i = currentIndex();
            if (i < 0)
                i = (direction > 0) ? 0 : (int) tables_.size() - 1;
            else
                i = (i + direction + (int) tables_.size()) % (int) tables_.size();
            loadTable (tables_[(size_t) i].file);
        }

        void browse()
        {
            //  Rebuilt on every open: the roots are folders a user can drop a
            //  table into while the editor is up, and a menu that is one click
            //  stale is worse than a walk of a thousand names.
            scanTables();

            juce::PopupMenu top;

            // Nothing to show is said out loud: an empty menu reads as a click
            // that missed, and the useful thing to know is that no root held a
            // table this build can load.
            if (tables_.empty())
            {
                top.addItem (-1, "no wavetables found", false, false);
                showBarMenu (bar_.namePill(), std::move (top), this, [] (WaveView&, int) {});
                return;
            }

            if (moddrag::traceEnabled())
                moddrag::trace ("wtbrowse  osc " + juce::String (osc_)
                                + "  tables " + juce::String ((int) tables_.size()));

            const int current = currentIndex();
            const juce::String currentLib = current >= 0 ? tables_[(size_t) current].library
                                                         : juce::String();
            juce::String currentFolder;
            if (current >= 0)
            {
                const juce::String& rel = tables_[(size_t) current].rel;
                const int slash = rel.lastIndexOfChar ('/');
                currentFolder = slash >= 0 ? rel.substring (0, slash) : juce::String ("Root");
            }

            //  Two levels under the bar, the shape the sample browser uses: the
            //  library comes first because that is what a reader navigates by
            //  ("the Serum tables", "my own"), and the library's own top-level
            //  folders are the second - Serum's Tables/Analog, Vital's
            //  <pack>/Wavetables.  Column breaks keep a pack of a hundred frames
            //  from running off the bottom of the screen.
            struct LibMenu
            {
                juce::String name;
                juce::StringArray folders;                     // first-seen order
                std::map<juce::String, juce::PopupMenu> menus;  // folder -> items
            };

            std::vector<LibMenu> libs;
            for (size_t i = 0; i < tables_.size(); ++i)
            {
                const auto& hit = tables_[i];
                // Grouped by the folder the file sits in, labelled by its own
                // name. Not "first segment / the rest": Vital keeps its tables
                // at <pack>/Wavetables/<category>/, so a first-segment split
                // would list them under "Factory" with half a path for a name.
                const int slash = hit.rel.lastIndexOfChar ('/');
                const juce::String folder = slash >= 0 ? hit.rel.substring (0, slash)
                                                       : juce::String ("Root");
                const juce::String label = slash >= 0 ? hit.rel.substring (slash + 1)
                                                      : hit.rel;

                size_t lib = 0;
                while (lib < libs.size() && libs[lib].name != hit.library)
                    ++lib;
                if (lib == libs.size())
                {
                    libs.push_back ({ hit.library, {}, {} });
                    lib = libs.size() - 1;
                }

                LibMenu& entry = libs[lib];
                if (! entry.folders.contains (folder))
                    entry.folders.add (folder);

                juce::PopupMenu& menu = entry.menus[folder];
                if (menu.getNumItems() > 0 && menu.getNumItems() % kMenuColumnBreak == 0)
                    menu.addColumnBreak();

                // Item ids are the table index + 1, which is how they were added
                // here. The grouping is this bar's own contribution; the
                // showMenuAsync-and-SafePointer half is showBarMenu's, along with
                // the reason it has to be that way.
                menu.addItem ((int) i + 1, label, true, (int) i == current);
            }

            for (auto& lib : libs)
            {
                if (lib.folders.size() == 1)
                {
                    // One folder is not a choice - Serum's Tables/Analog for a
                    // library that only shipped one pack reads better as its
                    // files than as a submenu holding a single entry.
                    top.addSubMenu (lib.name, lib.menus[lib.folders[0]], true, nullptr,
                                    lib.name == currentLib);
                    continue;
                }

                juce::PopupMenu byFolder;
                for (const auto& folder : lib.folders)
                    byFolder.addSubMenu (folder, lib.menus[folder], true, nullptr,
                                         lib.name == currentLib && folder == currentFolder);

                top.addSubMenu (lib.name, byFolder, true, nullptr, lib.name == currentLib);
            }

            showBarMenu (bar_.namePill(), std::move (top), this,
                         [] (WaveView& v, int result)
                         {
                             const int index = result - 1;
                             if (index >= 0 && index < (int) v.tables_.size())
                                 v.loadTable (v.tables_[(size_t) index].file);
                         });
        }

        void loadTable (const juce::File& file)
        {
            nlohmann::json wt;
            if (errawt::isJsonTableExtension (file))
            {
                // Envelope or bare vital table - unwrapOnLoad takes both and
                // hands back the engine's object either way.
                nlohmann::json doc;
                try { doc = nlohmann::json::parse (file.loadFileAsString().toStdString()); }
                catch (const std::exception&) { doc = nlohmann::json(); }
                if (! errawt::unwrapOnLoad (doc, wt))
                    return;
            }
            else
            {
                if (! fxp2vital::wavetableToJson (file, file.getFileNameWithoutExtension(), wt))
                    return;
            }
            auto* creator = proc_.engine().getWavetableCreator (osc_ - 1);
            if (creator == nullptr)
                return;
            creator->jsonToState (wt);

            // Which entry this table came from. The engine keeps a name, and a
            // name is no longer unique once four libraries are in the list, so
            // the path is remembered here - see currentIndex().
            loadedFile_ = file;

            // A load is otherwise invisible to a test (the wave trace only
            // reports a changed frame count, which two same-length tables
            // would not show), so say which file landed.
            if (moddrag::traceEnabled())
                moddrag::trace ("wtload  osc " + juce::String (osc_) + "  file "
                                + file.getFileName());

            syncFromEngine();
        }

        // ---- the table's own file operations ---------------------------------
        //  Right-clicking the picture. Vital's Wavetable3d carries the same
        //  short list (wavetable_3d.cpp:273); the three that are about the file
        //  are here, and its Copy/Paste/Initialize are not - those are edits,
        //  not file operations, and the editor that opens on a double click
        //  already owns editing.
        enum TableMenu
        {
            kLoadFile = 1,
            kSaveToWavetables,
            kCopy,
            kPaste,
            kInitialize,
            kTextToWavetable,
            kResynthesize,
            kBrowseLibrary
        };

        void showTableMenu()
        {
            juce::PopupMenu menu;
            menu.addItem (kLoadFile, "Load Wavetable File...");
            menu.addItem (kSaveToWavetables, "Save to Wavetables");
            menu.addSeparator();
            menu.addItem (kCopy, "Copy");
            // Offered only when there is something to paste - vital gates the
            // same item on hasMatchingSystemClipboard() (wavetable_3d.cpp:267),
            // and an item that is there but does nothing half the time is worse
            // than one that is not there.
            if (hasMatchingClipboard())
                menu.addItem (kPaste, "Paste");
            menu.addSeparator();
            menu.addItem (kInitialize, "Initialize");
            menu.addSeparator();
            // O-3. Beside "Synthesize Preset to Table" because it is the same
            // kind of thing - both fill the table from something that is not a
            // file already on disk - and Vital puts its own text item on the
            // line above its resynthesize one (wavetable_3d.cpp:273-274).
            menu.addItem (kTextToWavetable, "Text to Wavetable...");
            menu.addItem (kResynthesize, "Synthesize Preset to Table");
            menu.addSeparator();
            menu.addItem (kBrowseLibrary, "Browse Library");

            // Anchored on the view, because that is what was right-clicked - the
            // library menu's own bar is a strip at the top edge and a menu there
            // for a click down here would read as belonging to the wrong thing.
            // The launch and the lifetime guard are showBarMenu's; see its banner.
            showBarMenu (*this, std::move (menu), this,
                         [] (WaveView& v, int result)
                         {
                             switch (result)
                             {
                                 case kLoadFile:          v.chooseTableFile();      break;
                                 case kSaveToWavetables:  v.saveToWavetables();     break;
                                 case kCopy:              v.copyTable();            break;
                                 case kPaste:             v.pasteTable();           break;
                                 case kInitialize:        v.initializeTable();      break;
                                 case kTextToWavetable:   v.showTextToWavetable();  break;
                                 case kResynthesize:      v.resynthesizeToTable();  break;
                                 case kBrowseLibrary:     v.browse();               break;
                                 default: break;
                             }
                         });
        }

        void chooseTableFile()
        {
            // A .errawt is what this build writes and a .vitaltable is what every
            // earlier build (and the Vital library) writes; a .wav is what almost
            // every third-party table ships as. loadTable() reads all three, so
            // the picker offers exactly those.
            chooser_ = std::make_unique<juce::FileChooser> (
                "Load a wavetable",
                ErraSynthAudioProcessor::erraSynthWavetablesDir(),
                errawt::pickerPattern());

            juce::Component::SafePointer<WaveView> safe (this);
            chooser_->launchAsync (juce::FileBrowserComponent::openMode
                                       | juce::FileBrowserComponent::canSelectFiles,
                                   [safe] (const juce::FileChooser& fc)
                                   {
                                       if (safe == nullptr)
                                           return;
                                       const juce::File file = fc.getResult();
                                       if (file.existsAsFile())
                                           safe->loadTable (file);
                                   });
        }

        void saveToWavetables()
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_ - 1);
            auto* table = proc_.engine().getWavetable (osc_ - 1);
            if (creator == nullptr || table == nullptr)
                return;

            // Shared with Vital's own editor's "Save As Wavetable" - see
            // saveWavetableToLibrary above for the folder and the no-overwrite
            // rule, which is the one that has to be identical in both places.
            juce::File file = saveWavetableToLibrary (creator, juce::String (table->getName()));
            if (! file.existsAsFile())
                return;

            // The scan is cached on first use, and the whole point of saving
            // into the library is that the new file is reachable - so the cache
            // is dropped rather than left to age. The new file is also where
            // this bar is now, which is what the next arrow steps from.
            scanned_ = false;
            tables_.clear();
            loadedFile_ = file;

            if (moddrag::traceEnabled())
                moddrag::trace ("wtsave  osc " + juce::String (osc_) + "  file "
                                + file.getFileName());
        }

        // ---- the three edits vital puts beside the file operations ----------
        //  Vital's Wavetable3d carries Copy / Paste / Initialize in the same
        //  right-click menu (wavetable_3d.cpp:264-270). An earlier audit left
        //  them out on the reasoning that they are edits, not file operations.
        //  That is true, and it is also the whole problem: the menu is the only
        //  place either project offers them - the wavetable editor has none of
        //  the three (grep '"Copy"\|"Paste"\|"Initialize"' over vital's
        //  src/interface/wavetable/ comes back empty) - so leaving them off the
        //  picture menu is not deferring them to somewhere better, it is not
        //  having them.
        //
        //  None of the three is a second implementation of anything. The engine's
        //  own serialisation is what a library file holds: stateToJson() is what
        //  saveToWavetables() writes out, jsonToState() is what loadTable() reads
        //  in, and vital's loadDefaultWavetable() is one call to init()
        //  (wavetable_edit_section.cpp:567). The clipboard is system-wide text,
        //  so a table copied in Vital inside the DAW pastes here, and the other
        //  way round.
        void copyTable()
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_ - 1);
            if (creator == nullptr)
                return;

            const juce::String text (creator->stateToJson().dump());
            juce::SystemClipboard::copyTextToClipboard (text);

            if (moddrag::traceEnabled())
                moddrag::trace ("wtcopy  osc " + juce::String (osc_) + "  bytes "
                                + juce::String (text.length()));
        }

        // Whether Paste is worth offering. The clipboard holds whatever was
        // copied last - usually not a wavetable at all - so the test is the same
        // one the paste itself makes.
        bool hasMatchingClipboard() const
        {
            const juce::String text = juce::SystemClipboard::getTextFromClipboard();
            if (text.isEmpty())
                return false;

            const nlohmann::json wt = nlohmann::json::parse (text.toStdString(),
                                                             nullptr, false);
            return ! wt.is_discarded() && WavetableCreator::isValidJson (wt);
        }

        void pasteTable()
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_ - 1);
            if (creator == nullptr)
                return;

            const juce::String text = juce::SystemClipboard::getTextFromClipboard();
            if (text.isEmpty())
                return;

            // Parsed with exceptions off: throwing on ordinary clipboard text
            // would be using an exception for a case that is not exceptional.
            const nlohmann::json wt = nlohmann::json::parse (text.toStdString(),
                                                             nullptr, false);
            if (wt.is_discarded() || ! WavetableCreator::isValidJson (wt))
                return;

            creator->jsonToState (wt);

            // The picture is keyed off the table version and the name, and a
            // paste can land on a table with the same frame count and the same
            // name as the one it replaces; without this the picture would keep
            // showing the old table's trace.
            shownVersion_ = -1;
            shownName_ = juce::String();
            syncFromEngine();

            if (moddrag::traceEnabled())
                moddrag::trace ("wtpaste  osc " + juce::String (osc_) + "  name '"
                                + juce::String (creator->getName()) + "'");
        }

        void initializeTable()
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_ - 1);
            if (creator == nullptr)
                return;

            creator->init();

            shownVersion_ = -1;
            shownName_ = juce::String();
            syncFromEngine();

            if (moddrag::traceEnabled())
                moddrag::trace ("wtinit  osc " + juce::String (osc_) + "  name '"
                                + juce::String (creator->getName()) + "'");
        }

        // ---- O-3: Text to Wavetable -----------------------------------------
        //  The menu's way in. The field itself is the overlay declared above and
        //  is shown only while it is wanted, so this is show-and-focus rather
        //  than a dialog. It is now the only entry point, which is why the
        //  picture's right-click menu carries it in the same place Vital puts
        //  its own (wavetable_3d.cpp:273).
        void showTextToWavetable()
        {
            prompt_.setVisible (true);
            prompt_.toFront (false);
        }

        void synthesizeSentence (const juce::String& sentence)
        {
            if (sentence.isEmpty() || ttwtBusy_)
                return;

            if (! erraSapiAvailable())
            {
                setCaption ("No speech voice installed");
                repaint();
                return;
            }

            ttwtBusy_ = true;
            setCaption ("Synthesizing...");
            repaint();

            // A second of blocking COM in there, so it runs on a worker and comes
            // back through the message queue. SafePointer because the editor can
            // be closed while the voice is still talking, and this view would be
            // gone by the time it answers.
            juce::Component::SafePointer<WaveView> safe (this);
            const std::string utf8 = sentence.toStdString();

            juce::Thread::launch ([safe, utf8]
            {
                unsigned char* data = nullptr;
                unsigned int size = 0;
                const bool ok = erraSapiSynthesizeWav (utf8.c_str(), &data, &size);

                juce::MessageManager::callAsync ([safe, ok, data, size]
                {
                    if (safe == nullptr)
                    {
                        erraSapiFree (data);   // the view is gone; nobody else can
                        return;
                    }
                    safe->synthesisFinished (data, size, ok);
                });
            });
        }

        void synthesisFinished (unsigned char* data, unsigned int size, bool ok)
        {
            ttwtBusy_ = false;

            // Copied out before the free, so the wav the worker produced does not
            // have to outlive the message that hands it over.
            const juce::MemoryBlock wav (data, (size_t) size);
            erraSapiFree (data);

            if (! ok || wav.getSize() < 44)   // 44 = a bare RIFF header
            {
                // The reason goes to the trace, not to the caption: the caption
                // is 11px of accent type and the message is an HRESULT.
                if (moddrag::traceEnabled())
                    moddrag::trace ("wtttwfail  " + juce::String (erraSapiLastError()));

                setCaption ("Speech synthesis failed");
                repaint();
                return;
            }

            if (! importWavBytes (wav.getData(), (size_t) wav.getSize(),
                                  WavetableCreator::kTtwt, "TTWT"))
                setCaption ("Speech to wavetable failed");

            repaint();
        }

        // A wav in memory, through the same generator the drop gesture uses for
        // a wav on disk. kTtwt is the one conversion no drop can reach: it is the
        // vocoded generator with the pitch tracker's period cap lowered for
        // speech (wavetable_creator.cpp:242-250), which is what makes a spoken
        // sentence come out as a table instead of as noise.
        bool importWavBytes (const void* data, size_t size,
                             WavetableCreator::AudioFileLoadStyle style, const juce::String& name)
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_ - 1);
            if (creator == nullptr)
                return false;

            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            // This JUCE's createReaderFor takes the stream by unique_ptr and owns
            // it; there is no (stream, deleteStreamIfOpeningFails) overload here,
            // which is also why the reader - not this function - is what keeps
            // the wav alive. keepInternalCopy=true because the bytes handed in
            // belong to the caller (a MemoryBlock in synthesisFinished) and that
            // object is gone by the time the reader is read again.
            auto stream = std::make_unique<juce::MemoryInputStream> (data, size, true);
            std::unique_ptr<juce::AudioFormatReader> reader (
                formats.createReaderFor (std::move (stream)));
            if (reader == nullptr || reader->lengthInSamples <= 0)
            {
                // Distinguishable from "the voice failed", which is why this is
                // its own line: the caller above already traced that one.
                if (moddrag::traceEnabled())
                    moddrag::trace ("wtttwfail  unreadable wav: "
                                    + juce::String ((int) size) + " bytes, "
                                    + juce::String (reader == nullptr ? 0 : (int) reader->lengthInSamples)
                                    + " samples, "
                                    + juce::String (reader == nullptr ? 0.0 : reader->sampleRate)
                                    + " Hz");
                return false;
            }

            applySamples (*creator, *reader, style, name);

            if (moddrag::traceEnabled())
                moddrag::trace ("wtttw  osc " + juce::String (osc_) + "  bytes "
                                + juce::String ((int) size) + "  name " + name);

            return true;
        }

        // Vital's own resynthesis (wavetable_edit_section.cpp:683-706): play the
        // current patch and cut a table from the result. Four seconds at note 16
        // are its numbers, not tunables - the note sets the window the pitch
        // tracker is given and the length is what the tracker needs to settle.
        void resynthesizeToTable()
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_ - 1);
            if (creator == nullptr)
                return;

            constexpr float kSeconds = 4.0f;
            constexpr int kNote = 16;

            const int sampleRate = proc_.engine().getSampleRate();
            if (sampleRate <= 0)
                return;

            const int totalSamples = juce::roundToInt ((float) sampleRate * kSeconds);
            if (totalSamples <= 0)
                return;

            std::vector<float> audio ((size_t) totalSamples, 0.0f);
            proc_.engine().renderAudioForResynthesis (audio.data(), totalSamples, kNote);

            creator->clear();
            creator->initFromAudioFile (audio.data(), totalSamples, sampleRate,
                                        WavetableCreator::kPitched, FileSource::kWaveBlend);
            creator->setName ("Resynthesize");

            // The pitch tracker's window is one cycle of the note it was played
            // at; without this it keeps the default 2048-sample window and
            // tracks a different harmonic than the one the note names.
            if (auto* group = creator->getGroup (0))
                if (auto* source = dynamic_cast<FileSource*> (group->getComponent (0)))
                    source->setWindowSize ((double) sampleRate
                            / (double) vital::utils::midiNoteToFrequency ((vital::mono_float) kNote));

            creator->render();

            // The engine bumps its table version, so syncFromEngine() rebuilds
            // the picture; the shown-frame guard is cleared too because the new
            // table can land on the same frame count as the old one.
            shownVersion_ = -1;
            syncFromEngine();

            if (moddrag::traceEnabled())
                moddrag::trace ("wtresynth  osc " + juce::String (osc_) + "  samples "
                                + juce::String (totalSamples));
        }

        void scrubTo (float x)
        {
            if (shownFrames_ <= 1 || plot_.getWidth() <= 1.0f)
                return;

            const float rel = juce::jlimit (0.0f, 1.0f, (x - plot_.getX()) / plot_.getWidth());
            proc_.setControlValue (frameParam_, rel * (float) (shownFrames_ - 1));

            // The readout refreshes on the editor's 20Hz poll, which is too slow
            // to feel attached to the mouse. Pull the new frame in immediately;
            // syncFromEngine() sees the change because the engine already holds
            // the value we just wrote.
            syncFromEngine();
        }

        int osc_;
        std::string frameParam_;
        std::string viewParam_;
        std::vector<float> wave_;
        std::vector<std::vector<float>> allFrames_;
        std::vector<float> spectrum_;
        // SP transforms the current frame exactly as WaveFrame does: real
        // samples in, interleaved re/im out, magnitudes read off each bin.
        static constexpr int kSpectrumPoints = 160;
        std::vector<float> fftBuffer_;
        std::vector<TableHit> tables_;
        // The file this bar last loaded, or saved into the library. The engine
        // only carries a name, and names repeat across four libraries now.
        juce::File loadedFile_;
        bool scanned_ = false;
        juce::String scannedRoot_;   // what scanned_ is a claim about: every root
        // Held, not created on the stack: launchAsync() returns immediately and
        // the browser is still reading this object when it does.
        std::unique_ptr<juce::FileChooser> chooser_;
        WavetableBar bar_ { kAccentOsc.base };

        // True once a column has taken the bar over. The bar still belongs to
        // this object - it is a value member, and the column that hosts it is
        // destroyed with the view that owns it - but it is no longer a child
        // here, so resized() must stop placing it or the two would fight over
        // the same component on every layout pass.
        bool barHandedOff_ = false;

        // O-3: the sentence field, shown over the picture only while the table
        // menu has asked for it. A TextEditor rather than a Label because it
        // takes the keyboard - an IME included - with no plumbing of our own.
        TtwtPrompt prompt_ { kAccentOsc.base };
        // True from the return key until the worker answers, so a second press
        // cannot stack a second synthesis on a field that is already busy.
        bool ttwtBusy_ = false;

        // The view switch, sitting on the plot's bottom-left corner the way
        // Vital's dimension badge does. It is a child component rather than a
        // spot on the waveform so its hover reads as a button and its click
        // cannot be mistaken for the scrub gesture underneath.
        class DimensionBadge : public juce::Component,
                               public juce::SettableTooltipClient
        {
        public:
            DimensionBadge()
            {
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
                setTooltip ("Wavetable view: 3D / 2D / SP");
            }

            std::function<void()> onClick;

            void setLabel (const juce::String& text)
            {
                if (text == text_)
                    return;
                text_ = text;
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (osui::kWidgetBg);
                g.fillRoundedRectangle (r, 2.5f);
                g.setColour (hover_ ? osui::kHeadingText : osui::kBodyText.withAlpha (0.75f));
                g.setFont (osui::labelFont (9.5f));
                g.drawText (text_, r, juce::Justification::centred, false);
            }

            void mouseEnter (const juce::MouseEvent&) override { hover_ = true; repaint(); }
            void mouseExit (const juce::MouseEvent&) override { hover_ = false; repaint(); }
            void mouseUp (const juce::MouseEvent& e) override
            {
                if (onClick && e.mouseWasClicked())
                    onClick();
            }

        private:
            juce::String text_ { "2D" };
            bool hover_ = false;
        };

        // The three render types, in the engine's own order. Vital's
        // RenderType enum is { kWave3d, kWave2d, kFrequencyAmplitudes } and
        // its kWavetableDimensionNames[] = { "3D", "2D", "SP" } is indexed by
        // exactly that, so the parameter value *is* the render type:
        //   0 = 3D, 1 = 2D (the default), 2 = SP / spectrum.
        // The parameter's own ValueDetails labels say "Off / On / 3D", which
        // is Vital's generic indexed-parameter table leaking through - it is
        // not the real naming, and kWavetableDimensionNames is authoritative.
        static constexpr int kThreeD = 0, kWave2d = 1, kSpectrum = 2;
        static constexpr int kNumViews = 3;

        static juce::String dimensionName (int mode)
        {
            switch (mode)
            {
                case kThreeD:   return "3D";
                case kSpectrum: return "SP";
                case kWave2d:
                default:        return "2D";
            }
        }

        DimensionBadge dimension_;

        static constexpr int kBarH = 17;

        int viewMode_ = -1;
        // The band the pointer is over while a file is dragged across the
        // picture, or kZoneNone when no drag is in progress. Only the overlay
        // reads it: the drop itself re-derives the band from the final y, so a
        // drag that leaves without a fileDragExit cannot arm the wrong one.
        int dropZone_ = kZoneNone;
        // What the column reads to drive the frame bar it now owns. Kept apart
        // from shownFrames_/shownFrame_ on purpose: those only move when the
        // picture is rebuilt, and a single-frame table (or no table at all)
        // returns early without touching them - so a bar driven from those would
        // keep showing the last table's frame count. These are written on every
        // path through syncFromEngine, which is what makes "no table" a value
        // the bar can render instead of a stale one.
        int barFrames_ = 0;
        int barFrame_ = 0;
        int shownFrame_ = -1;
        int shownFrames_ = -1;
        int shownVersion_ = -1;
        int tracedFrame_ = -1;
        int tracedFrames_ = -1;
        int tracedView_ = -1;
        float tracedRaw_ = -1.0e9f;
        float tracedValue_ = -1.0e9f;
        juce::String shownName_;
        juce::String tracedName_;
    };

    // ========================================================================
    //  Envelope shape, and the shape you can pull.
    //
    //  Six times and three curve powers are enough to draw the whole thing, so
    //  this needs nothing from the engine beyond the parameter values. That is
    //  also why it can *write* them: an envelope's shape is not a buffer the
    //  engine owns and renders, it is those nine parameters, so a drag here is
    //  the same read-modify-write a knob does and the dial underneath moves with
    //  it for free. The LFO next door is the opposite case - its shape is a
    //  LineGenerator, no parameter reaches it, and its editor has to hold a
    //  pointer into the engine instead.
    //
    //  Eight handles, vital's set and vital's mapping (envelope_editor.cpp:130-159),
    //  because a shape editor that leaves a corner anywhere other than where the
    //  hand dropped it is worse than no editor:
    //
    //    delay / attack / hold / release corners   drag along x: that one time
    //    the decay corner                          along x the decay time, and
    //                                              down the *sustain level* -
    //                                              which is why five corners
    //                                              carry six times
    //    three power handles, one per segment      bend that segment
    //
    //  A power handle is *relative*: 0.06 a pixel (vital's
    //  kPowerMouseMultiplier), so the handle stays under the hand instead of
    //  jumping to wherever the pointer first landed. The parameter itself runs
    //  -20..20, which sounds enormous next to a strip this short, but
    //  powerScale() has done nearly all of its work by +-4 - across this plot
    //  that is 0.12 to 0.88 of the way up a segment, against 0.05 to 0.95 for
    //  the whole range - so 0.06 is a full visual pull, not a crawl. And it sits on
    //  the line, so the press that starts a double-click must not arm as a drag
    //  - otherwise the one gesture a tooltip promises here (double-click a
    //  power handle to straighten it) is the one gesture that cannot happen.
    //
    //  The axis is a *time window*, the way vital's is: the plot is worth
    //  `drawWindow()` seconds, so a grid line is a time and the ruler under it
    //  can print one. Three things come as one mechanism - the grid, the ruler
    //  and the magnifying glass - because a grid with no time under it is
    //  decoration, not an axis (envelope_editor.cpp:917-984, :261-279).
    //
    //  What is *not* copied is vital's fixed window. Vital always holds an
    //  absolute one (4s at start) and nothing rescales it, so a 20ms pluck is a
    //  hairline against the left edge. Here the window starts in "whole view":
    //  it tracks the envelope's own span plus vital's own reset buffer
    //  (kResetBuffer, 25%), which is why the plot looks exactly as it did before
    //  any of this existed. Zooming by any means freezes it to seconds;
    //  double-clicking the glass gives it back to the span.
    //
    //  The freeze on the first press matters, and it is the one real difference
    //  in behaviour: while the window tracks the span, every pixel a corner is
    //  dragged moves the span, which moves the window, which moves the corner
    //  back out from under the same pixel - the gesture would chase itself. So
    //  the press that arms a drag pins the window first, and only then is the
    //  mapping linear the way vital's always is.
    // ========================================================================
    class EnvCurveView : public EngineView
    {
    public:
        // The handles, in the order they are hit-tested: the five corners first
        // (so a corner wins a tie against the power handle sitting on top of
        // it), then the three segment midpoints. kDelay..kRelease double as the
        // segment index each corner *ends*: 0 delay, 1 attack, 2 hold, 3 decay,
        // 4 release.
        enum Handle
        {
            kNone = -1,
            kDelay = 0,
            kAttack,
            kHold,
            kSustain,
            kRelease,
            kAttackPower,
            kDecayPower,
            kReleasePower,
            kHandleCount
        };

        EnvCurveView (ErraSynthAudioProcessor& p, int envNumber)
            : EngineView (p, kAccentEnv),
              prefix_ ("env_" + std::to_string (envNumber) + "_"),
              envNumber_ (envNumber)
        {
            syncFromEngine();
        }

        void syncFromEngine() override
        {
            Shape s;
            s.delay   = secondsFor (prefix_ + "delay");
            s.attack  = secondsFor (prefix_ + "attack");
            s.hold    = secondsFor (prefix_ + "hold");
            s.decay   = secondsFor (prefix_ + "decay");
            s.release = secondsFor (prefix_ + "release");
            s.sustain = engineDrivenValue (proc_, prefix_ + "sustain",
                                           engineRawValue (proc_, prefix_ + "sustain"));
            s.attackPower  = engineRawValue (proc_, prefix_ + "attack_power");
            s.decayPower   = engineRawValue (proc_, prefix_ + "decay_power");
            s.releasePower = engineRawValue (proc_, prefix_ + "release_power");

            // The envelope's own playhead, from the stage readout the audio
            // thread publishes - the same source and the same stage mapping
            // vital's EnvelopeEditor animates from. Checked before the shape
            // early return: the cursor moves on ticks where the shape does not.
            const float stage = proc_.envPhase (envNumber_);
            float t = -1.0f;
            const float span = s.delay + s.attack + s.hold + s.decay + s.release;
            if (stage >= 2.0f && span > 1.0e-5f)
                t = stageTime (s, (int) stage, stage - std::floor (stage)) / span;
            if (t != cursorT_)
            {
                cursorT_ = t;
                repaint();
            }

            // The shadow advances on every tick, including the ones after the
            // release has stopped the playhead: a highlight that only moved when
            // the cursor did would sit at full brightness for as long as the note
            // is held, which is the one thing a trail is not allowed to do.
            //
            // Handed a fraction of the *window*, not of the span: the trail is
            // drawn across the plot's width, and the plot is now worth a number
            // of seconds the span does not always fill. A shadow two metres
            // ahead of the playhead would be worse than none.
            const float trailPhase = t >= 0.0f
                                   ? t * span / juce::jmax (1.0e-5f, drawWindow())
                                   : t;
            if (trail_.advance (trailPhase))
                repaint();

            // A shadow is not a value, so "how much of the plot is alight" is the
            // only thing about it a test can ask - and it cannot ask the picture.
            // Same gate as the shape's own line below.
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("modsweep  env_" + juce::String (envNumber_)
                                + "  lit " + juce::String (trail_.litColumns())
                                + "  phase " + juce::String (t, 4));

            // Before the shape early return: the numbers the drawing is built
            // from, readable on every tick whether or not a modulator is moving
            // them. This is what proves an envelope follows its modulation.
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("envcurve  " + juce::String (prefix_)
                                + "  delay " + juce::String (s.delay, 4)
                                + "  attack " + juce::String (s.attack, 4)
                                + "  hold " + juce::String (s.hold, 4)
                                + "  decay " + juce::String (s.decay, 4)
                                + "  release " + juce::String (s.release, 4)
                                + "  sustain " + juce::String (s.sustain, 4));

            // The handles sit on the shape and are expressed in the window's
            // frame, so the census has to follow both: a rectangle published for
            // where a control used to be is worse than publishing nothing.
            const bool moved = ! published_ || getScreenPosition() != shownAt_;
            if (s.sameAs (shape_) && ! moved)
                return;

            shape_ = s;
            setCaption (captionFor (s));
            repaint();

            // Only once it actually landed - the position is remembered from a
            // successful publication, not from the attempt. A window that has
            // been built but not placed yet has no plot to describe, and marking
            // that as published would keep the real census from ever arriving.
            if (publishHandles())
            {
                shownAt_ = getScreenPosition();
                published_ = true;
            }
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            const float total = totalTime();
            if (total <= 1.0e-5f || r.getWidth() < 8.0f || r.getHeight() < 6.0f)
                return;

            // The curve is drawn over the whole plot. The time scale is painted
            // inside it, along the floor (drawGrid): a scale that borrows a
            // strip from the plot takes that strip off the plate too, and then
            // this envelope's floor sits eleven pixels above the LFO's next to
            // it. Standing on the same floor matters more than keeping the
            // digits clear of the shading.
            const bool gridded = griddedPlot();
            const auto plot = r;

            if (gridded)
                drawGrid (g, r, plot);

            // Everything up to the ruler is clipped to the plot: the curve is
            // free to leave the window now, and a line that runs on past a
            // zoomed edge into the knobs below would read as a bug rather than
            // as the part that is off-screen.
            juce::Graphics::ScopedSaveState clipped (g);
            g.reduceClipRegion (plot.toNearestInt());

            //  The fill reaches the plot's own edge, not one pixel above it.
            //  It used to stop short - the inset was there for the curve's
            //  stroke, and applying it to the fill as well left a white line
            //  between the shaded area and the ruler that read as the envelope
            //  not coming down all the way. The stroke keeps half a pixel of
            //  room through yAt; the area underneath it does not need any.
            const float yBottom = plot.getBottom();
            const float sustainY = yAt (plot, sustainValue());

            juce::Path p;
            p.startNewSubPath (xAt (plot, 0.0f), yAt (plot, 0.0f));

            // Five segments, walked through the same value function the handles
            // are placed with. The delay and the hold are flat and could be one
            // lineTo each, but they are sampled like the rest on purpose: one
            // code path is the only reason the picture and the grab points
            // cannot come apart. The attack looks mirrored and it is - vital
            // shapes it with powerScale(1 - t) because it draws top-down, so the
            // bottom-up travel here is what matches the engine.
            static constexpr int kSteps = 20;
            for (int seg = 0; seg < 5; ++seg)
            {
                const float t0 = segStart (seg);
                const float t1 = cumTime (seg);
                if (t1 <= t0)
                    continue;                       // a zero-length segment draws nothing

                for (int i = 1; i <= kSteps; ++i)
                {
                    const float f = (float) i / (float) kSteps;
                    p.lineTo (xAt (plot, t0 + (t1 - t0) * f), yAt (plot, segmentValue (seg, f)));
                }
            }

            // the sustain level, so the flat part reads as a level and not a gap
            g.setColour (osui::kBody.withAlpha (0.4f));
            g.drawHorizontalLine ((int) sustainY, plot.getX(), plot.getRight());

            juce::Path filled (p);
            filled.lineTo (plot.getRight(), yBottom);
            filled.lineTo (plot.getX(), yBottom);
            filled.closeSubPath();

            g.setColour (accent_.base.withAlpha (neu::areaAlpha (0.16f)));
            g.fillPath (filled);

            // The part of the timeline that has already been played, over the
            // fill and under the line - so the line stays the thing being read
            // and the shadow stays the thing being watched. See SweepTrail.
            // The trail counts in fractions of the *window*, not of the span, so
            // a zoomed-out window puts the played stretch where it really is
            // instead of stretching it across the whole plot.
            trail_.paint (g, plot, accent_.base);

            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                         juce::PathStrokeType::rounded));

            // The playhead rides on top, at the time the stage readout named -
            // through the same window mapping the shape is drawn with.
            drawTimeCursor (g, plot, xAt (plot, cursorT_ * total), accent_.base);

            // A handle is what the pointer aims at, so it is drawn last and it is
            // drawn where handleCentre says it is - the same function the hit
            // test and the census go through. And only where the gesture is on:
            // handles on a curve that cannot be pulled would be a promise the
            // view does not keep.
            if (! editable_)
                return;

            for (int id = 0; id < kHandleCount; ++id)
            {
                if (! handleVisible (id, plot))
                    continue;

                const auto c = handleCentre (id, plot);
                const bool isPower = id >= kAttackPower;
                const float outer = isPower ? 7.0f : 11.0f;
                const float inner = isPower ? 3.5f : 7.0f;
                const bool lit = id == active_ || (active_ < 0 && id == hover_);

                g.setColour (osui::kTextBg);
                g.fillEllipse (juce::Rectangle<float> (outer, outer).withCentre (c));
                g.setColour (lit ? ostheme::inkOn (osui::kTextBg, juce::Colours::white)
                                 : juce::Colour (accent_.base).withAlpha (isPower ? 0.7f : 1.0f));
                g.fillEllipse (juce::Rectangle<float> (inner, inner).withCentre (c));
            }

            // The glass comes last, so it is on top of whatever the curve does
            // beneath it: it parks on the sustain shelf, and a line drawn through
            // an icon reads as a drawing mistake rather than as a button.
            drawZoomButton (g, plot);
        }

    public:
        // ---- the gesture ---------------------------------------------------
        //
        //  Interception is the whole switch, the way it is for the pullable
        //  pictures: a view that does not take clicks cannot be dragged, and
        //  there is no second flag that could come to disagree with what the
        //  component actually does. The host turns it on - the dock does, for the
        //  envelope - and the tooltip travels with it, so a curve that cannot be
        //  dragged never says that it can.
        void setEditable (bool on) override
        {
            if (on == editable_)
                return;

            editable_ = on;
            setInterceptsMouseClicks (on, false);
            setMouseCursor (on ? juce::MouseCursor::PointingHandCursor
                               : juce::MouseCursor::NormalCursor);
            setTooltip (on ? "Drag a corner to set its time, drag the decay corner up or down "
                             "for the sustain level, drag a small handle at a segment's middle "
                             "to bend it, double-click one of those to straighten it; drag the "
                             "glass to zoom the time axis, double-click it to fit the envelope"
                           : juce::String());
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            // The gesture, not only its result: from the numbers alone a press
            // that never arrived, a press that landed on nothing and a press this
            // view refused look exactly alike, and the click count only exists at
            // the moment of the press.
            gestureScreen_ = e.getScreenPosition();

            // The glass is a button, not a handle: it has to be claimed before
            // hitHandle() sees the press, or the nearest corner wins a press
            // meant for the corner of the frame.
            if (overZoomButton (e.position))
            {
                zoomDrag_ = true;
                zoomLastY_ = e.position.y;
                frozenWindow_ = effectiveWindow();
                repaint();
                traceZoom ("press");
                return;
            }

            beginGesture (e.position, e.getNumberOfClicks());
            traceGrab ("down", e.getNumberOfClicks());
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            gestureScreen_ = e.getScreenPosition();

            if (zoomDrag_)
            {
                // Per pixel, the way vital's DragMagnifyingGlass is measured
                // (envelope_section.cpp:53-61 hands the editor a raw delta):
                // pulling up shortens the window, which magnifies.
                const float dy = e.position.y - zoomLastY_;
                zoomLastY_ = e.position.y;
                if (std::abs (dy) > 0.0f)
                    zoomBy (std::pow (2.0f, kZoomPerPixel * dy));
                return;
            }

            applyGesture (e.position);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            gestureScreen_ = e.getScreenPosition();

            if (zoomDrag_)
            {
                zoomDrag_ = false;
                frozenWindow_ = 0.0f;
                repaint();
                traceZoom ("up");
                return;
            }

            endGesture();
            traceGrab ("up", e.getNumberOfClicks());
        }

        // Vital zooms on the wheel too (envelope_editor.cpp:255-259), and it is
        // the gesture a trackpad reaches for first. Only claimed over the plot:
        // anywhere else the wheel belongs to whatever is under it.
        void mouseWheelMove (const juce::MouseEvent& e,
                             const juce::MouseWheelDetails& wheel) override
        {
            if (! editable_ || ! griddedPlot() || ! plotArea().contains (e.position))
            {
                juce::Component::mouseWheelMove (e, wheel);
                return;
            }

            zoomBy (std::pow (2.0f, -wheel.deltaY));
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            // The glass's own promise: back to the whole envelope.
            if (overZoomButton (e.position))
            {
                resetZoom();
                return;
            }

            // The one double-click promise the curve makes: straighten a bent
            // segment. The press that begins a double-click must not have moved
            // anything - beginGesture() refuses to arm on the second press - so
            // this is the half that does the work.
            const int id = hitHandle (e.position);
            if (id < kAttackPower)
                return;

            if (! setRaw (handleName (id), 0.0f))
                return;

            syncFromEngine();
            traceDrag (handleName (id));
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            if (! editable_)
                return;

            const bool overGlass = overZoomButton (e.position);
            if (overGlass != hoverZoom_)
            {
                hoverZoom_ = overGlass;
                repaint();
            }

            if (overGlass)
            {
                // A corner behind the glass must not stay lit: the pointer is on
                // the button, and a lit handle is a claim about what a drag will
                // grab.
                if (hover_ != kNone)
                {
                    hover_ = kNone;
                    repaint();
                }
                setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
                return;
            }

            const int id = hitHandle (e.position);
            if (id == hover_)
                return;

            hover_ = id;
            setMouseCursor (id == kNone ? juce::MouseCursor::PointingHandCursor
                                        : juce::MouseCursor::DraggingHandCursor);
            repaint();
        }

        // Where the handles are, told the way the LFO editor tells its own: only
        // when tracing was asked for, and only once there is a plot to describe.
        // Nothing outside this view can derive them - they sit on the current
        // shape, in the current window - so the view has to say where they are.
        //
        // Returns whether it actually wrote, which is what the caller remembers
        // the window position against. An attempt that found nothing to describe
        // must not be recorded as a publication, or the real census never comes.
        bool publishHandles()
        {
            if (! moddrag::traceEnabled() || ! isShowing() || ! editable_
                || plot_.getWidth() < 8.0f || plot_.getHeight() < 6.0f)
                return false;

            // Both corners go through the transform chain, not just the origin.
            //
            // `plotArea()` is in component units and the screen is not, and the
            // two part company as soon as `uiScale` is anything but 1: the body
            // sits under a 0.75 transform, so a 334px-wide plot covers 250.5px
            // of screen. Publishing the component width beside a screen origin
            // made this rect a third too wide, and a reader that trusted it
            // aimed 125px to the right of the glass - into the block next door,
            // which answered with nothing at all. Handles were wrong by the same
            // mechanism but less visibly: correct at the plot's top-left, off by
            // up to a quarter of the width at the far end.
            //
            // Converting the far corner rather than multiplying by a remembered
            // scale is what makes this hold under any transform, including ones
            // added later: whatever the parent chain does, both ends see it.
            const auto area = plotArea();
            const auto tl = localPointToGlobal (area.getTopLeft().roundToInt());
            const auto br = localPointToGlobal (area.getBottomRight().roundToInt());
            const auto plot = juce::Rectangle<int>::leftTopRightBottom (tl.x, tl.y, br.x, br.y);
            const float scaleX = area.getWidth()  > 1.0f ? (float) plot.getWidth()  / area.getWidth()  : 1.0f;
            const float scaleY = area.getHeight() > 1.0f ? (float) plot.getHeight() / area.getHeight() : 1.0f;

            // `handleCentre` answers in the plot's own space, so a point becomes
            // a screen point by taking its distance from the plot's top-left,
            // scaling that, and adding the converted corner - not by scaling an
            // absolute coordinate, which would scale the inset too.
            const auto toScreen = [&] (juce::Point<float> p)
            {
                return juce::Point<float> ((float) plot.getX() + (p.x - area.getX()) * scaleX,
                                           (float) plot.getY() + (p.y - area.getY()) * scaleY);
            };

            // The plot rectangle, not the component: the handles live in the
            // plot, and a reader that had only the component would have to know
            // the 3px inset to get from one to the other. `editable` is carried
            // here rather than inferred, because interception is what makes a
            // drag possible and "no message arrived" must not be read out of a
            // switch that was never thrown.
            //
            // `window` and `zoomed` join it now that the axis is a time window:
            // a handle's `t` is in seconds and its screen x is not, so a reader
            // that wants to check one against the other needs the divisor - and
            // which of the two window modes produced it.
            moddrag::trace ("envplot  " + juce::String (prefix_) + "  screen "
                            + juce::String (plot.getX()) + " "
                            + juce::String (plot.getY()) + " "
                            + juce::String (plot.getWidth()) + " "
                            + juce::String (plot.getHeight())
                            + "  span " + juce::String (totalTime(), 5)
                            + "  window " + juce::String (drawWindow(), 5)
                            + "  zoomed " + (zoomed_ ? "1" : "0")
                            + "  sustain " + juce::String (sustainValue(), 5)
                            + "  editable " + (editable_ ? "1" : "0"));

            // Every visible handle, with the two numbers it is placed from: how
            // far along the timeline it sits and what the curve is worth there.
            // A reader can check those against the envcurve line's own
            // parameters rather than trusting the rectangle alone - which is the
            // point, since a rectangle says where something was drawn and nothing
            // about what it means. `t` and `v` come out of the same switch pair
            // handleCentre is built from, so they cannot describe a handle the
            // drawing did not place.
            for (int id = 0; id < kHandleCount; ++id)
            {
                if (! handleVisible (id, area))
                    continue;

                // Same rulers as the plot above: the offset is in component
                // units and the origin is on screen, so the offset gets the
                // plot's own scale. The hit size goes with it - a box that
                // stayed 11 component px would be a third larger than the
                // handle it describes once the body is scaled down.
                const auto c = toScreen (handleCentre (id, area));
                moddrag::trace ("envhandle  " + juce::String (prefix_) + handleName (id)
                                + "  screen "
                                + juce::String (juce::roundToInt (c.x)) + " "
                                + juce::String (juce::roundToInt (c.y))
                                + " " + juce::String (juce::roundToInt (11.0f * scaleX))
                                + " " + juce::String (juce::roundToInt (11.0f * scaleY))
                                + "  t " + juce::String (timeOf (id), 5)
                                + "  v " + juce::String (valueOf (id), 5));
            }
            return true;
        }

    private:
        // ---- where the handles are -----------------------------------------
        //
        //  One switch pair for the position, one function that turns it into a
        //  point. Three copies of "where is the attack corner" is exactly how a
        //  handle ends up a few pixels off the curve it belongs to - a failure
        //  that nothing else in this file would catch - so the drawing, the hit
        //  test and the published census all come through here.

        // How far along the timeline this handle sits, in seconds. The five
        // corners sit at the *end* of the segment they name.
        float timeOf (int id) const
        {
            switch (id)
            {
                case kDelay:       return cumTime (0);
                case kAttack:      return cumTime (1);
                case kHold:        return cumTime (2);
                case kSustain:     return cumTime (3);
                case kRelease:     return cumTime (4);
                case kAttackPower: return 0.5f * (cumTime (0) + cumTime (1));
                case kDecayPower:  return 0.5f * (cumTime (2) + cumTime (3));
                default:           return 0.5f * (cumTime (3) + cumTime (4));
            }
        }

        // What the curve is worth there. The power handles sit on the *curve*,
        // not on a straight line between the segment's ends - which is the whole
        // reason to grab one, and the reason they move when nothing about them
        // changed.
        float valueOf (int id) const
        {
            switch (id)
            {
                case kDelay:       return 0.0f;
                case kAttack:      return 1.0f;
                case kHold:        return 1.0f;
                case kSustain:     return sustainValue();
                case kRelease:     return 0.0f;
                case kAttackPower: return segmentValue (1, 0.5f);
                case kDecayPower:  return segmentValue (3, 0.5f);
                default:           return segmentValue (4, 0.5f);
            }
        }

        juce::Point<float> handleCentre (int id, juce::Rectangle<float> r) const
        {
            return juce::Point<float> (xAt (r, timeOf (id)), yAt (r, valueOf (id)));
        }

        // vital's gates (envelope_editor.cpp:150-159), kept because they are
        // what stops a short segment from stacking three handles on one pixel,
        // and a handle that cannot be told from its neighbour cannot be grabbed.
        // The threshold is vital's own 3px; the power gates measure each
        // segment's own width, where vital measures the decay's from the
        // attack's end - the same number only while the hold is zero.
        bool handleVisible (int id, juce::Rectangle<float> r) const
        {
            constexpr float kMinSegmentPx = 3.0f;

            // A zoomed window shows a slice of the envelope, and a handle past
            // its right edge is not "off to one side" - it is not in this
            // picture at all. Drawing it half outside the plot would put a grab
            // point under the hand at a time the window does not show.
            if (timeOf (id) > drawWindow() + 1.0e-4f)
                return false;

            auto width = [&] (float seconds)
            {
                return r.getWidth() * seconds / juce::jmax (1.0e-5f, drawWindow());
            };

            switch (id)
            {
                case kDelay:
                    return width (cumTime (0)) > kMinSegmentPx;
                case kHold:
                    return width (cumTime (2) - cumTime (1)) > kMinSegmentPx;
                case kAttackPower:
                    return width (cumTime (1) - cumTime (0)) > kMinSegmentPx;
                case kDecayPower:
                    // A sustain at the top or at zero flattens the segment it
                    // would bend, so there is nothing there for it to bend.
                    return width (cumTime (3) - cumTime (2)) > kMinSegmentPx
                        && sustainValue() < 1.0f;
                case kReleasePower:
                    return width (cumTime (4) - cumTime (3)) > kMinSegmentPx
                        && sustainValue() > 0.0f;
                default:
                    return true;
            }
        }

        // Which handle the pointer is on, or kNone. Nearest wins; a corner wins a
        // tie against the power handle sitting on top of it, because the corner
        // is the one that cannot be reached any other way. There is no grab
        // radius: vital's editor has no dead zone either, and a strip seventy
        // pixels tall cannot afford one - every point in the plot is nearer to
        // some handle than to nothing.
        int hitHandle (juce::Point<float> pos) const
        {
            const auto area = plotArea();
            if (! editable_ || ! area.contains (pos))
                return kNone;

            // Nothing inside the plot is farther than its own diagonal, so that
            // is the "no candidate yet" value and no <limits> include is needed.
            float best = area.getWidth() * area.getWidth()
                       + area.getHeight() * area.getHeight();
            int found = kNone;

            for (int id = kDelay; id <= kRelease; ++id)
            {
                if (! handleVisible (id, area))
                    continue;
                const float d = handleCentre (id, area).getDistanceSquaredFrom (pos);
                if (d <= best)
                {
                    best = d;
                    found = id;
                }
            }

            for (int id = kAttackPower; id < kHandleCount; ++id)
            {
                if (! handleVisible (id, area))
                    continue;
                const float d = handleCentre (id, area).getDistanceSquaredFrom (pos);
                if (d < best)
                {
                    best = d;
                    found = id;
                }
            }
            return found;
        }

        // ---- how a drag becomes numbers ------------------------------------

        bool beginGesture (juce::Point<float> pos, int clicks)
        {
            const int id = hitHandle (pos);
            hover_ = id;

            active_ = kNone;
            dragDownY_ = pos.y;
            dragStartPower_ = 0.0f;

            // The second press of a double-click arms nothing. A power handle
            // sits on the line and the tooltip promises that double-clicking one
            // straightens it, so without this the one place a user is told to
            // double-click is the one place the second press is swallowed as the
            // start of a drag.
            if (id == kNone || clicks >= 2)
                return false;

            // Pin the window before the first pixel of travel. While the window
            // tracks the span, dragging a corner changes the span, which changes
            // the window, which moves the corner back out from under the same
            // pointer - the drag would chase itself and never settle. Vital
            // never meets this because its window is always already absolute;
            // this line is what buys that property here.
            if (! zoomed_)
            {
                zoomed_ = true;
                windowTime_ = wholeViewWindow();
            }
            frozenWindow_ = effectiveWindow();

            if (id >= kAttackPower)
                dragStartPower_ = powerOf (id);

            active_ = id;
            repaint();
            return true;
        }

        void applyGesture (juce::Point<float> pos)
        {
            if (active_ == kNone || plot_.getWidth() <= 1.0f || plot_.getHeight() <= 1.0f)
                return;

            bool moved = false;

            if (active_ >= kAttackPower)
            {
                // Relative, and measured from where the press was rather than
                // from the last event, so the gesture is reversible and does not
                // accumulate rounding. 0.06 a pixel is vital's
                // kPowerMouseMultiplier: the parameter runs -20..20, but
                // powerScale() = (e^(power*t) - 1) / (e^power - 1) is monotone
                // and has flattened out by about +-4, so six hundredths of a
                // parameter per pixel is a whole visual swing across this strip
                // rather than a crawl.
                //
                // Pulling *up* raises the bend for all three segments, and that
                // is worth writing down because it is not obvious: powerScale is
                // decreasing in the power, so a rising power lifts the drawn
                // midpoint of every segment - including the two that run
                // downwards. It comes out the same way for the attack as for the
                // decay and the release only because the attack's time is
                // mirrored in the drawing (1 - t). vital's editor measures y
                // downwards and reaches the same feel from the other direction.
                moved = setRaw (handleName (active_),
                                dragStartPower_ + (dragDownY_ - pos.y) * kPowerMouseMultiplier);
            }
            else if (active_ == kSustain)
            {
                // One handle, two parameters: along is the decay time, down is
                // the sustain level. That is the whole reason five corners carry
                // six times.
                setSeconds ("decay", secondsAt (pos.x) - segStart (3));
                // valueAt, not a fresh 1 - (y - top) / height: this has to be
                // the exact inverse of the yAt() the handle is drawn with, or
                // the handle jumps a pixel the moment it is touched and never
                // quite sits under the pointer.
                moved = setRaw ("sustain", valueAt (plot_, pos.y));
            }
            else
            {
                // kDelay..kRelease are 0..4 - the segment this corner *ends* - so
                // the corner's own time is the pointer's time less everything
                // that comes before that segment.
                moved = setSeconds (handleName (active_), secondsAt (pos.x) - segStart (active_));
            }

            if (! moved)
                return;

            // The shape the handles are placed with is read back here rather than
            // assumed, so what is published after a drag is what the engine holds
            // and not what this gesture hoped for.
            syncFromEngine();
            traceDrag (handleName (active_));
        }

        void endGesture()
        {
            if (active_ == kNone)
                return;

            active_ = kNone;
            frozenWindow_ = 0.0f;
            repaint();
        }

        // The plot's width is worth the window the drag *started* with, frozen
        // there on purpose - see the note on the window at the top of the class.
        // vital's gesture is linear in the pointer for the same reason, and a
        // mapping that rescaled itself as the shape changed would make a long
        // drag curve away from the pointer.
        //
        // The release corner used to fall out of this for free: on a normalised
        // axis its end sat exactly on the right edge, so `f` was always 1 and the
        // expression collapsed to "the travel this drag has made". It is a real
        // position now, because the window is 25% wider than the span at rest -
        // so grabbing it and moving right lengthens the envelope instead of
        // nudging it, which is what vital's release corner does too.
        float secondsAt (float x) const
        {
            const float f = juce::jlimit (0.0f, 1.0f,
                                          (x - plot_.getX()) / juce::jmax (1.0f, plot_.getWidth()));
            return f * drawWindow();
        }

        // A time is stored compressed and shown in seconds, so a gesture that
        // reasons in seconds has to come back through the same mapping the
        // drawing goes out through - otherwise a drag lands somewhere other than
        // where it looks, by an amount that depends on the parameter.
        bool setSeconds (const char* what, float seconds)
        {
            const std::string name = prefix_ + what;
            const auto* d = detailsFor (name);
            if (d == nullptr)
                return false;

            const double raw = fromDisplayed (juce::jmax (0.0f, seconds), *d);
            if (! std::isfinite (raw))
                return false;

            return proc_.setControlValue (name, (vital::mono_float) juce::jlimit ((double) d->min,
                                                                                 (double) d->max, raw));
        }

        // Sustains and powers are shown as themselves, so a gesture in those
        // units is already the stored one and only needs the parameter's own
        // range - which the processor would clamp to anyway, but a value the
        // view knows is out of range must not be handed over as if it were meant.
        bool setRaw (const char* what, float v)
        {
            const std::string name = prefix_ + what;
            const auto* d = detailsFor (name);
            const double lo = d != nullptr ? (double) d->min : 0.0;
            const double hi = d != nullptr ? (double) d->max : 1.0;
            return proc_.setControlValue (name, (vital::mono_float) juce::jlimit (lo, hi, (double) v));
        }

        float powerOf (int id) const
        {
            switch (id)
            {
                case kAttackPower: return shape_.attackPower;
                case kDecayPower:  return shape_.decayPower;
                default:           return shape_.releasePower;
            }
        }

        // ---- what the gesture says it did ----------------------------------

        void traceGrab (const char* what, int clicks) const
        {
            if (! moddrag::traceEnabled() || ! isShowing())
                return;

            // `editable` is in here so that a missing envgrab line can be told
            // apart from a switch nobody threw: if the host never turned the
            // gesture on, a message that arrives still writes this line.
            moddrag::trace (juce::String ("envgrab  ") + juce::String (prefix_) + "  " + what
                            + "  hit " + (hover_ == kNone ? juce::String ("none")
                                                          : juce::String (handleName (hover_)))
                            + "  armed " + (active_ == kNone ? juce::String ("none")
                                                             : juce::String (handleName (active_)))
                            + "  clicks " + juce::String (clicks)
                            + "  editable " + (editable_ ? "1" : "0")
                            + "  at " + juce::String (gestureScreen_.x)
                            + " " + juce::String (gestureScreen_.y));
        }

        // One line per edit: the whole shape as the engine now reports it, so a
        // drag that landed somewhere unexpected is readable as numbers rather
        // than as a picture that moved. Read out of the parameters rather than
        // copied from what was written - a picture that changed says nothing
        // about whether the value did.
        void traceDrag (const char* handle) const
        {
            if (! moddrag::traceEnabled() || ! isShowing())
                return;

            moddrag::trace (juce::String ("envdrag  ") + juce::String (prefix_)
                            + "  handle " + handle
                            + "  delay " + juce::String (shape_.delay, 5)
                            + "  attack " + juce::String (shape_.attack, 5)
                            + "  hold " + juce::String (shape_.hold, 5)
                            + "  decay " + juce::String (shape_.decay, 5)
                            + "  sustain " + juce::String (shape_.sustain, 5)
                            + "  release " + juce::String (shape_.release, 5)
                            + "  attack_power " + juce::String (shape_.attackPower, 5)
                            + "  decay_power " + juce::String (shape_.decayPower, 5)
                            + "  release_power " + juce::String (shape_.releasePower, 5)
                            + "  at " + juce::String (gestureScreen_.x)
                            + " " + juce::String (gestureScreen_.y));
        }

        // vital's own constant (envelope_editor.h:37), kept at its value because
        // the *feel* is what was being copied: parameter units per pixel of
        // travel. See applyGesture for why six hundredths suits a strip this
        // short even though the parameter runs -20..20.
        static constexpr float kPowerMouseMultiplier = 0.06f;

        static const char* handleName (int id)
        {
            switch (id)
            {
                case kDelay:       return "delay";
                case kAttack:      return "attack";
                case kHold:        return "hold";
                case kSustain:     return "sustain";
                case kRelease:     return "release";
                case kAttackPower: return "attack_power";
                case kDecayPower:  return "decay_power";
                default:           return "release_power";
            }
        }

        // ---- the shape, as numbers ----------------------------------------

        float totalTime() const
        {
            return shape_.delay + shape_.attack + shape_.hold
                 + shape_.decay + shape_.release;
        }

        float sustainValue() const
        {
            return juce::jlimit (0.0f, 1.0f, shape_.sustain);
        }

        // The cumulative time at the *end* of a segment: 0 delay, 1 attack,
        // 2 hold, 3 decay, 4 release. A corner's x is one of these, and every one
        // of them is also a time the drawing plots through.
        float cumTime (int seg) const
        {
            const Shape& s = shape_;
            switch (seg)
            {
                case 0: return s.delay;
                case 1: return s.delay + s.attack;
                case 2: return s.delay + s.attack + s.hold;
                case 3: return s.delay + s.attack + s.hold + s.decay;
                default: return totalTime();
            }
        }

        float segStart (int seg) const
        {
            return seg <= 0 ? 0.0f : cumTime (seg - 1);
        }

        // Each segment's drawn value at its own fraction t - the one description
        // of the shape, walked by the drawing and sampled by the power handles.
        float segmentValue (int seg, float t) const
        {
            const Shape& s = shape_;
            const float sus = sustainValue();
            switch (seg)
            {
                case 0: return 0.0f;
                case 1: return 1.0f - vital::futils::powerScale (1.0f - t, s.attackPower);
                case 2: return 1.0f;
                case 3: return 1.0f - (1.0f - sus) * vital::futils::powerScale (t, s.decayPower);
                default: return sus * (1.0f - vital::futils::powerScale (t, s.releasePower));
            }
        }

        // ---- the time window ------------------------------------------------
        //
        //  Two modes, and the flag is what tells them apart: "whole view" tracks
        //  the envelope's own span (so the picture never depends on how long the
        //  envelope happens to be), and "zoomed" is a fixed number of seconds
        //  the user chose. A zero windowTime_ is not an edge case to guard
        //  against - it is the whole-view state itself.
        float wholeViewWindow() const
        {
            return juce::jmax (kMinWindowSize, totalTime() * (1.0f + kResetBuffer));
        }

        float effectiveWindow() const
        {
            if (! zoomed_ || windowTime_ <= 0.0f)
                return wholeViewWindow();
            return juce::jlimit (kMinWindowSize, kMaxWindowSize, windowTime_);
        }

        // What the picture is drawn in. Frozen while a gesture runs, which is
        // the one difference from effectiveWindow() and the thing that makes a
        // drag linear - see the top of the class.
        float drawWindow() const
        {
            return frozenWindow_ > 0.0f ? frozenWindow_ : effectiveWindow();
        }

        // A zoomed-out plot is the whole envelope plus buffer, so the grid has
        // room; a 40px sliver of dock has neither the width for a ruler nor the
        // height to give up 11 of its pixels. `editable_` is in here because the
        // ruler is a *reading* tool - it belongs on the editor, and the same
        // class put down read-only is a picture.
        bool griddedPlot() const
        {
            return editable_ && plot_.getWidth() >= 120.0f && plot_.getHeight() >= 36.0f;
        }

        //  The plot the curve, the handles and the hit test all measure in. It is
        //  the view's own plot rectangle with nothing taken off it: the time
        //  scale lives inside that rectangle (drawGrid), so there is no second
        //  number to keep in step.
        juce::Rectangle<float> plotArea() const
        {
            return plot_;
        }

        juce::Rectangle<float> zoomButton (juce::Rectangle<float> plot) const
        {
            return { plot.getRight() - kZoomButtonSize - 3.0f, plot.getY() + 3.0f,
                     kZoomButtonSize, kZoomButtonSize };
        }

        bool overZoomButton (juce::Point<float> pos) const
        {
            return griddedPlot() && zoomButton (plotArea()).contains (pos);
        }

        void zoomBy (float amount)
        {
            const float base = frozenWindow_ > 0.0f ? frozenWindow_ : effectiveWindow();
            const float next = juce::jlimit (kMinWindowSize, kMaxWindowSize, base * amount);
            if (std::abs (next - base) <= 1.0e-6f * juce::jmax (1.0f, base))
                return;                             // already at an end stop

            zoomed_ = true;
            windowTime_ = next;
            frozenWindow_ = next;                   // a drag keeps its own anchor
            repaint();
            traceZoom ("zoom");
        }

        void resetZoom()
        {
            zoomed_ = false;
            windowTime_ = 0.0f;
            frozenWindow_ = 0.0f;
            repaint();
            traceZoom ("reset");
        }

        // The grid and the ruler under it, drawn in vital's own steps
        // (envelope_editor.cpp:917-984): a major division every 4^n/2 seconds, a
        // minor one a quarter of that, and the minor grid faded out as the window
        // approaches the next power. Without the fade the density jumps by four
        // at every step and the plot flickers when a drag crosses one.
        void drawGrid (juce::Graphics& g, juce::Rectangle<float> all,
                       juce::Rectangle<float> plot) const
        {
            const float window = drawWindow();
            if (window <= 1.0e-6f)
                return;

            const float powers = std::log (window) / std::log ((float) kRulerDivision);
            const int division = (int) std::floor (powers);
            const float transition = powers - (float) division;
            const float bigChunk = std::pow ((float) kRulerDivision, (float) division) * 0.5f;
            const float littleChunk = bigChunk / (float) kRulerDivision;

            const float fade = juce::jlimit (0.0f, 1.0f, 1.0f - transition);
            const float littleAlpha = 0.15f * fade * fade;

            const int last = juce::jmin (kMaxGridLines * kRulerDivision,
                                         (int) std::ceil (window / littleChunk) + 1);

            for (int i = 1; i < last; ++i)
            {
                const float t = (float) i * littleChunk;
                if (t >= window)
                    break;

                const bool major = (i % kRulerDivision) == 0;
                const float alpha = major ? 0.30f : littleAlpha;
                if (alpha <= 0.004f)
                    continue;

                g.setColour (osui::kBody.withAlpha (alpha));
                g.drawVerticalLine ((int) xAt (all, t), plot.getY(), plot.getBottom());
            }

            // The ruler prints a time under every major line, and only where the
            // text still fits: a label that runs off the right edge of a 300px
            // plot is worse than the one before it.
            g.setFont (osui::uifont::font (osui::metrics::kFontTiny, false));

            for (int i = kRulerDivision; i < last; i += kRulerDivision)
            {
                const float t = (float) i * littleChunk;
                if (t >= window)
                    break;

                const float x = xAt (all, t);
                const auto label = formatTime (t);
                const float width = (float) label.length() * 5.4f + 2.0f;
                if (x + width > all.getRight())
                    break;

                //  Body text, not body. `kBody` is the hairline-and-decoration
                //  slot: at 0.66 alpha on this plate the scale was legible only
                //  if you already knew it read 500ms, which is not a scale.
                //  The grid lines stay on kBody - they are meant to recede.
                //
                //  Painted in the last kRulerHeight of the plot, not under it.
                //  Taking the strip out of the plot and hanging the digits below
                //  the plate was the wrong trade: the plot's floor is then
                //  eleven pixels above every other picture's in the dock, so the
                //  envelope stops short of the LFO beside it - the same "not
                //  coming down" the corner used to have, moved from inside the
                //  plate to under it. A scale is part of the data area; the
                //  glyphs sit just clear of the floor, which is where the
                //  envelope's own tail lands, so the two only ever meet at the
                //  very bottom row of pixels.
                g.setColour (osui::kBodyText.withAlpha (0.88f));
                g.drawText (label, juce::Rectangle<float> (x + 2.0f,
                                                           plot.getBottom() - kRulerHeight,
                                                           width, kRulerHeight),
                            juce::Justification::centredLeft, false);
            }
        }

        // vital's formatTime (envelope_editor.cpp:26-34): milliseconds below a
        // second, tenths above it. Seconds with an integer value lose the ".0",
        // which is the one place this improves on the original - "1s" is a ruler
        // mark, "1.0s" is a measurement.
        static juce::String formatTime (float time)
        {
            if (time < 1.0f)
                return juce::String (juce::roundToInt (time * 1000.0f)) + "ms";

            const float seconds = std::floor (time * 10.0f) / 10.0f;
            if (std::abs (seconds - std::floor (seconds)) < 1.0e-4f)
                return juce::String (juce::roundToInt (seconds)) + "s";
            return juce::String (seconds, 1) + "s";
        }

        void drawZoomButton (juce::Graphics& g, juce::Rectangle<float> plot) const
        {
            const auto b = zoomButton (plot);
            const bool hot = hoverZoom_ || zoomDrag_;

            // A plate under the icon: the glass parks on the sustain shelf and a
            // curve drawn through an icon reads as a drawing mistake rather than
            // as a button. kTextBg is the plot's own plate colour, so this is a
            // hole in the picture and not a new element on it.
            g.setColour (osui::kTextBg.withAlpha (0.85f));
            g.fillRoundedRectangle (b, 3.0f);
            g.setColour (osui::kBody.withAlpha (hot ? 0.25f : 0.12f));
            g.drawRoundedRectangle (b, 3.0f, 1.0f);

            const auto c = b.getCentre().translated (-1.2f, -1.2f);
            constexpr float kRadius = 4.0f;
            g.setColour (accent_.base.withAlpha (hot ? 1.0f : 0.65f));
            g.drawEllipse (juce::Rectangle<float> (kRadius * 2.0f, kRadius * 2.0f).withCentre (c), 1.3f);
            g.drawLine (c.x + kRadius * 0.72f, c.y + kRadius * 0.72f,
                        c.x + kRadius * 1.6f, c.y + kRadius * 1.6f, 1.4f);
        }

        void traceZoom (const char* what) const
        {
            if (! moddrag::traceEnabled() || ! isShowing())
                return;

            moddrag::trace ("envwindow  " + juce::String (prefix_) + "  " + what
                            + "  window " + juce::String (drawWindow(), 5)
                            + "  whole " + juce::String (wholeViewWindow(), 5)
                            + "  zoomed " + (zoomed_ ? "1" : "0")
                            + "  total " + juce::String (totalTime(), 5));
        }

        float xAt (const juce::Rectangle<float>& r, float t) const
        {
            return r.getX() + r.getWidth() * t / juce::jmax (1.0e-5f, drawWindow());
        }

        static float yAt (const juce::Rectangle<float>& r, float value)
        {
            //  Half a pixel of inset, not a whole one. The stroke is 1.4 wide,
            //  so a centre on the edge hangs 0.2px outside and the clip takes
            //  that; a centre a whole pixel inside leaves a visible band of
            //  background under a full sustain - the "it never comes all the
            //  way down" the LFO never showed, because its curve is measured
            //  straight off the plot's edge.
            const float bottom = r.getBottom() - 0.5f;
            const float top    = r.getY() + 0.5f;
            return bottom - (bottom - top) * juce::jlimit (0.0f, 1.0f, value);
        }

        // The exact inverse of yAt(), so a drag reads the level the drawing
        // would have put at that height. Its own half-pixel inset is the whole
        // reason it is not written out at the call site.
        static float valueAt (const juce::Rectangle<float>& r, float y)
        {
            const float bottom = r.getBottom() - 0.5f;
            const float top    = r.getY() + 0.5f;
            return juce::jlimit (0.0f, 1.0f, (bottom - y) / juce::jmax (1.0e-5f, bottom - top));
        }

        struct Shape
        {
            float delay = 0.0f, attack = 0.0f, hold = 0.0f;
            float decay = 0.0f, sustain = 1.0f, release = 0.0f;
            float attackPower = 0.0f, decayPower = 0.0f, releasePower = 0.0f;

            bool sameAs (const Shape& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-4f; };
                return near (delay, o.delay) && near (attack, o.attack) && near (hold, o.hold)
                    && near (decay, o.decay) && near (sustain, o.sustain) && near (release, o.release)
                    && near (attackPower, o.attackPower)
                    && near (decayPower, o.decayPower)
                    && near (releasePower, o.releasePower);
            }
        };

        // Where stage `stage` sits at fraction `f` of its own duration, in
        // seconds along the drawn timeline.
        //  The stage ids are vital's VoiceEvent values, not an ordinal count of
        //  the segments: 1 is the delay (the engine already has the note and
        //  ramps its own position through it, envelope.cpp:49-58), then 2
        //  attack, 3 hold, 4 decay, 5 release. Reading them as "1 attack" is
        //  how the cursor ends up one segment ahead of the shape underneath it -
        //  and how the release, being a value this switch never named, goes
        //  unanimated entirely.
        //  Stage 1 has no case on purpose: envPhase() drops the delay exactly
        //  as vital's EnvelopeEditor does, so it never reaches this switch.
        static float stageTime (const Shape& s, int stage, float f)
        {
            switch (stage)
            {
                case 2: return s.delay + f * s.attack;
                case 3: return s.delay + s.attack + f * s.hold;
                case 4: return s.delay + s.attack + s.hold + f * s.decay;
                default: return s.delay + s.attack + s.hold + s.decay + f * s.release;
            }
        }

        // Time parameters are stored as a compressed value and shown in seconds,
        // so the drawing has to ask for the displayed form or the segments come
        // out wildly the wrong length.
        float secondsFor (const std::string& name) const
        {
            // Driven, matching Vital: EnvelopeEditor builds its shape from
            // getOutputsTotal(attack_outputs_, attack_slider_->getValue()) and
            // the four siblings (envelope_editor.cpp:336-392), so an envelope
            // whose attack is being modulated draws the modulated attack.
            const float raw = engineDrivenValue (proc_, name, engineRawValue (proc_, name));
            if (const auto* d = detailsFor (name))
                return juce::jmax (0.0f, (float) toDisplayed (raw, *d));
            return juce::jmax (0.0f, raw);
        }

        static juce::String captionFor (const Shape& s)
        {
            return "A " + juce::String (s.attack, 2) + "  D " + juce::String (s.decay, 2)
                 + "  S " + juce::String (juce::roundToInt (s.sustain * 100.0f)) + "%"
                 + "  R " + juce::String (s.release, 2);
        }

        std::string prefix_;
        int envNumber_ = 0;
        Shape shape_;
        float cursorT_ = -1.0f;      // playhead position as a fraction of the timeline
        SweepTrail trail_;           // what the playhead has already swept

        // The gesture's own state. `hover_` is what the pointer is on, and it is
        // also what a press arms; `active_` is what a drag is moving. Both are
        // kNone for a press that landed on nothing, and `active_` also stays
        // kNone for the second press of a double-click.
        bool editable_ = false;
        int hover_ = kNone;
        int active_ = kNone;

        // The span the plot's width is worth, frozen when the press landed, and
        // the two readings a power drag is measured from. See secondsAt().
        float dragDownY_ = 0.0f;
        float dragStartPower_ = 0.0f;

        // ---- the window -----------------------------------------------------
        //
        //  `zoomed_` false is "whole view": the window tracks the span and
        //  windowTime_ is not read at all. True means the user picked a number
        //  of seconds, and only then is it clamped into the range. `frozenWindow_`
        //  is non-zero only while a gesture runs (see drawWindow).
        bool zoomed_ = false;
        float windowTime_ = 0.0f;
        float frozenWindow_ = 0.0f;

        // The glass under the pointer, and the drag that a press on it starts.
        // Kept beside the handle state rather than inside it: the glass is not a
        // handle - it is not hit-tested, it is not published, and it moves the
        // window instead of the shape.
        bool hoverZoom_ = false;
        bool zoomDrag_ = false;
        float zoomLastY_ = 0.0f;

        // vital's numbers, at their values because the *feel* is what was copied.
        static constexpr float kResetBuffer = 0.25f;      // kResetBuffer
        static constexpr float kMinWindowSize = 0.01f;
        static constexpr float kMaxWindowSize = 64.0f;
        static constexpr float kZoomPerPixel = 0.02f;     // kMouseWheelSensitivity
        static constexpr float kRulerHeight = 11.0f;      // one kFontTiny line
        static constexpr int kRulerDivision = 4;          // kRulerDivisionSize
        static constexpr int kMaxGridLines = 40;
        static constexpr float kZoomButtonSize = 16.0f;

        // Where the last gesture said it was, in screen coordinates. An edit that
        // lands in the wrong place and one that never arrived look identical from
        // the shape alone, and the position is the part a test that posts mouse
        // messages can get wrong.
        juce::Point<int> gestureScreen_ { -1, -1 };

        // The window position the published census describes. A window that moves
        // republishes; one that does not stays quiet. `published_` is separate
        // from the position because the first publication has nothing to compare
        // against - and a sentinel position is a value some real window could
        // have had.
        juce::Point<int> shownAt_;
        bool published_ = false;
    };

    // ========================================================================
    //  LFO shape, editable - the one picture in this editor that writes.
    //
    //  An LFO's shape is not a parameter. It is a LineGenerator the engine owns,
    //  renders into its own buffer and serialises by hand, so no
    //  setControlValue() reaches it: the pointer getLfoSource() hands out is the
    //  only way in. That same pointer is why this is a live display rather than a
    //  legend - the array drawn here is the array the next block reads, so a drag
    //  is audible while it happens and a preset saved afterwards keeps it.
    //  A read-only twin of this picture used to sit next door, drawing the same
    //  data and unable to change it. It lost its call site and was removed
    //  (backlog C-1), and keeping only the editor is the right split anyway:
    //  a 110px tile would only ever be a preview, this is the editor.
    //
    //  Vital's LFO panel is the model, minus its freehand paint mode and its
    //  import/export, both of which need a toolbar and this is a strip:
    //    drag a handle        move that corner
    //    drag a mid handle    bend that segment (the engine's power curve)
    //    double-click         add a corner where you clicked
    //    right-click          remove a corner, or flip the whole shape
    //
    //  The curve itself is not re-derived from the points. It is read straight
    //  out of the buffer LineGenerator::render() fills, flipped back into point
    //  space, because drawing an interpolation that looks like the engine's but
    //  is not is how a curve editor ends up disagreeing with what you hear.
    // ========================================================================
    class LfoCurveEditor : public EngineView
    {
    public:
        LfoCurveEditor (ErraSynthAudioProcessor& p, int lfoNumber)
            : EngineView (p, kAccentLfo),
              line_ (p.engine().getLfoSource (lfoNumber - 1)),
              lfo_ (lfoNumber)
        {
            setInterceptsMouseClicks (true, false);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTooltip ("Drag a handle to reshape this LFO - double-click the line to add "
                        "one, right-click a handle to remove it or flip the shape. "
                        "The switch beside the tabs swaps the interpolation between a "
                        "straight line and the engine's smooth curve");
            //  No caption row. The only place this view is used turns the base
            //  class's caption off anyway, and what that row carried - the point
            //  count and the interpolation switch - is now split: the count is
            //  gone (it is a number you can see), the switch is in the block's
            //  header row. See resized().
            captionVisible_ = false;
            syncFromEngine();
        }

        //  The whole view is the plot, and the 11px caption row that used to be
        //  taken off its top is gone. That row carried the point count and the
        //  interpolation switch; the count is not worth 11px on the block with
        //  the least of it (this plot was 61px against the envelope's 72, so the
        //  three curves did not even start level), and the switch moved up to
        //  the block's header row - see ModSourceDock::SmoothButton.
        void resized() override
        {
            plot_ = getLocalBounds().toFloat().reduced (3.0f);
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            EngineView::paint (g);
        }

        void syncFromEngine() override
        {
            if (line_ == nullptr)
            {
                setCaption ("no LFO source");
                return;
            }

            // The engine's cycle position. Checked before the render-count
            // early return: the cursor sweeps on ticks where the shape has not
            // changed, which is the whole point of a time cursor.
            const float phase = proc_.lfoPhase (lfo_);
            if (phase != phase_)
            {
                phase_ = phase;
                repaint();
            }

            // The shadow advances on every tick, whether the shape moved or not.
            // An LFO is the one modulator here whose cycle wraps, so this is also
            // where the trail is told the tail belongs to both ends of the plot.
            // The note serial rides along because TRIGGER = Trigger restarts the
            // phase on every note, and a restart is not a wrap: without it, a fast
            // run of notes lights the whole plot over and over.
            if (trail_.advance (phase, proc_.lfoPhaseNote (lfo_)))
                repaint();

            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("modsweep  lfo_" + juce::String (lfo_)
                                + "  lit " + juce::String (trail_.litColumns())
                                + "  phase " + juce::String (phase, 4));

            // The render count is the engine's own edit counter, so this redraws
            // when a preset load or another window changes the shape, and not
            // otherwise - the buffer is 2048 floats and copying it per frame
            // would be the expensive part of a 60Hz repaint.
            const int renderCount = line_->getRenderCount();
            if (renderCount == shownRender_ && ! points_.empty())
                return;

            shownRender_ = renderCount;
            readCurve();
            setCaption (juce::String (points_.size()) + " PT"
                        + (line_->smooth() ? "  SMOOTH" : ""));
            repaint();
        }

        // Where the grab handles are, and what the engine holds underneath them.
        //
        // Same contract as the dock's own dump: only when tracing is asked for,
        // and only once the component has a screen position to report. A test
        // needs the first part because the handles sit on the current shape and
        // their positions cannot be derived from the plot rectangle alone. It
        // needs the second part because a dump taken after a drag is a read-back
        // out of LineGenerator rather than a copy of what was drawn - which is
        // the whole question, since a picture that changed says nothing about
        // whether the shape the audio thread reads changed with it.
        // The engine's edit counter as it stands, so the dock can tell when the
        // rectangles it published for these handles have gone stale - which they
        // do as soon as the shape moves, because a power handle sits on the
        // rendered curve rather than at a height computed from its own value.
        int engineRenderCount() const
        {
            return line_ != nullptr ? line_->getRenderCount() : -1;
        }

        void dumpHandles()
        {
            if (line_ == nullptr || points_.empty() || ! isShowing())
                return;

            // Converted at both corners for the same reason as the envelope's
            // census: component units and screen units only agree while the body
            // is unscaled, and a point at the far end of a 0.75-scaled plot was
            // published a quarter of the plot's width away from where it is.
            const int count = line_->getNumPoints();
            const auto tl = localPointToGlobal (plot_.getTopLeft().roundToInt());
            const auto br = localPointToGlobal (plot_.getBottomRight().roundToInt());
            const auto plot = juce::Rectangle<int>::leftTopRightBottom (tl.x, tl.y, br.x, br.y);
            const float scaleX = plot_.getWidth()  > 1.0f ? (float) plot.getWidth()  / plot_.getWidth()  : 1.0f;
            const float scaleY = plot_.getHeight() > 1.0f ? (float) plot.getHeight() / plot_.getHeight() : 1.0f;
            const auto toScreen = [&] (juce::Point<float> p)
            {
                return juce::Point<float> ((float) plot.getX() + (p.x - plot_.getX()) * scaleX,
                                           (float) plot.getY() + (p.y - plot_.getY()) * scaleY);
            };

            // The plot rectangle, not the component rectangle: the handles are
            // positioned in the plot, and a caller that had the component would
            // have to know the 3px inset and the 11px caption strip to get from
            // one to the other. Both this line and the edit line report the same
            // rectangle under the same field name for that reason.
            moddrag::trace ("curve       screen "
                            + juce::String (plot.getX()) + " "
                            + juce::String (plot.getY()) + " "
                            + juce::String (plot.getWidth()) + " "
                            + juce::String (plot.getHeight())
                            + "  points " + juce::String (count)
                            + "  drawn " + juce::String ((int) points_.size())
                            + "  renders " + juce::String (line_->getRenderCount()));

            // The switch used to be published here, because it was a control
            // inside this view and its rectangle could not be derived from the
            // plot. It is a component of the block's header row now, so it
            // publishes itself in the dock's layout dump.

            auto dump = [&] (const juce::String& kind, int index, juce::Point<float> centre,
                             const juce::String& engine)
            {
                const auto box = juce::Rectangle<float> (11.0f * scaleX, 11.0f * scaleY)
                                     .withCentre (centre);
                moddrag::trace ("handle " + kind + " " + juce::String (index) + "  screen "
                                + juce::String (juce::roundToInt (box.getX())) + " "
                                + juce::String (juce::roundToInt (box.getY()))
                                + " " + juce::String (juce::roundToInt (box.getWidth()))
                                + " " + juce::String (juce::roundToInt (box.getHeight()))
                                + "  engine " + engine);
            };

            // Five decimals: an interior point may not pass its neighbour by more
            // than 0.005, so a coarser read-out could hide a real but small move.
            for (int i = 0; i < count && i < (int) points_.size(); ++i)
            {
                const auto engine = line_->getPoint (i);
                dump ("pt", i, toScreen (pointCentre (i, plot_)),
                      juce::String (engine.first, 5) + " " + juce::String (engine.second, 5));
            }

            for (int i = 0; i + 1 < count; ++i)
                dump ("pw", i, toScreen (segmentCentre (i, plot_)),
                      juce::String (line_->getPower (i), 5));
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (curve_.size() < 2 || r.getWidth() < 8.0f || r.getHeight() < 8.0f)
                return;

            // Grid at quarters, so the shape has an axis to be read against and a
            // dropped handle shows how far it moved.
            g.setColour (osui::kBody.withAlpha (0.16f));
            for (int i = 1; i < 4; ++i)
                g.drawVerticalLine ((int) (r.getX() + r.getWidth() * i / 4.0f),
                                    r.getY(), r.getBottom());
            g.setColour (osui::kBody.withAlpha (0.3f));
            g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());

            // Where the playhead has been: under the curve, over the grid. The
            // grid is an axis, and an axis that vanishes for part of its length
            // once per cycle is worse than no grid at all.
            trail_.paint (g, r, accent_.base);

            const int n = (int) curve_.size();
            auto xAt = [&] (int i) { return r.getX() + r.getWidth() * (float) i / (float) (n - 1); };

            // Height is added, not subtracted, because point space measures y from
            // the top: vital's LineEditor::setPointPositions() puts a point with
            // y = 1 on the bottom edge (padY() there is an identity pad, so the
            // 1 - ... in it is the whole flip). Value 1 at the bottom is also what
            // the numbers say - vital shows a point as 1 - y - so this is the
            // orientation the panel is read in, and the handles below use the same
            // expression for the same reason.
            auto yAt = [&] (float v) { return r.getY() + r.getHeight() * juce::jlimit (0.0f, 1.0f, v); };

            juce::Path p;
            p.startNewSubPath (xAt (0), yAt (curve_[0]));
            for (int i = 1; i < n; ++i)
                p.lineTo (xAt (i), yAt (curve_[(size_t) i]));

            g.setColour (accent_.base.withAlpha (0.2f));
            g.strokePath (p, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved));
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));

            // The playhead under the handles: it says which part of the shape
            // is sounding now, and a drag that lands on it still grabs the
            // handle that lives there.
            drawTimeCursor (g, r, r.getX() + r.getWidth() * phase_, accent_.base);

            // Segment power handles: one per gap, at the gap's midpoint. They are
            // part of the curve rather than a second row of widgets, which is what
            // makes them reachable in a strip this short.
            for (size_t i = 0; i + 1 < points_.size(); ++i)
            {
                const auto c = segmentCentre ((int) i, r);
                g.setColour (accent_.base.withAlpha (activePower_ == (int) i ? 0.95f : 0.4f));
                g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (c));
            }

            for (size_t i = 0; i < points_.size(); ++i)
            {
                const auto c = pointCentre ((int) i, r);
                const bool active = activePoint_ == (int) i;
                g.setColour (osui::kTextBg);
                g.fillEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre (c));
                // "This is the one you are holding" as a change of end rather
                // than as white: the ring it sits in is kTextBg, which a skin can
                // make pale, and a white dot in a pale ring is not a highlight -
                // it is nothing at all.
                g.setColour (active ? ostheme::inkOn (osui::kTextBg, juce::Colours::white)
                                    : juce::Colour (accent_.base));
                g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (c));
            }
        }

    public:
        void mouseDown (const juce::MouseEvent& e) override
        {
            // The gesture, not only its result. From the edit line alone the
            // three cases that matter here are indistinguishable: the press
            // never arrived, it arrived and was not counted as a double-click,
            // or it arrived and the editor refused the point. The middle one is
            // what a pointer that moved produces, and it is invisible without
            // the click count, which only exists at the moment of the press.
            traceGesture ("down", e);

            if (line_ == nullptr || points_.empty())
                return;

            const auto pos = e.position;
            gestureScreen_ = e.getScreenPosition();

            // The second press of a double-click must not arm anything. A power
            // handle sits on the line at the middle of its segment, and the
            // tooltip promises "double-click the line to add one" - so without
            // this the one place a user is told to double-click is the one place
            // the double-click is swallowed as a power nudge, and the point they
            // asked for is never inserted.
            if (e.getNumberOfClicks() >= 2)
            {
                activePoint_ = activePower_ = -1;
                return;
            }

            activePoint_ = hitPoint (pos);
            activePower_ = activePoint_ >= 0 ? -1 : hitPower (pos);

            // A power drag is relative to where it started, not absolute: the
            // handle sits on the curve, and an absolute mapping would make a
            // segment jump the moment you touched it.
            if (activePower_ >= 0)
            {
                powerDragStart_ = pos;
                powerDragStartPower_ = line_->getPower (activePower_);
            }

            if (e.mods.isPopupMenu())
            {
                showMenu (activePoint_, e.getScreenPosition());
                activePoint_ = activePower_ = -1;
                repaint();
                return;
            }

            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            traceGesture ("dbl-click", e);

            if (line_ == nullptr || points_.empty() || plot_.getWidth() <= 1.0f)
                return;

            // Where you clicked, not where the curve is: the useful gesture is
            // "put a corner here", and the new point is then draggable.
            const auto pos = e.position;
            gestureScreen_ = e.getScreenPosition();
            const float x = juce::jlimit (0.0f, 1.0f, (pos.x - plot_.getX()) / plot_.getWidth());
            // From the top, the way the curve is drawn and the way a point is
            // reported: anything else puts the new corner at the mirror of the click.
            const float y = juce::jlimit (0.0f, 1.0f,
                                          (pos.y - plot_.getY()) / plot_.getHeight());

            // addPoint wants the index the new point takes, which is the first
            // existing point to its right.
            int index = (int) points_.size() - 1;
            for (size_t i = 0; i < points_.size(); ++i)
                if (points_[i].first > x)
                {
                    index = (int) i;
                    break;
                }

            // The first point starts the cycle and cannot be pushed aside, so a
            // click to the left of it is ignored. Beyond that the only thing
            // that makes a new point invalid is landing on top of a neighbour -
            // the points are read in order, so a pair that is out of order is a
            // segment running backwards. Refusing the final segment as well (the
            // old "index >= size - 1" test) silently made "double-click the line
            // to add a point" work on the left half of the line and not on the
            // right, which is why it looked like a missed click.
            if (index <= 0)
                return;

            if (x <= points_[(size_t) index - 1].first + 0.005f
                || x >= points_[(size_t) index].first - 0.005f)
                return;

            line_->addPoint (index, { x, y });
            commit();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (line_ == nullptr || points_.empty() || plot_.getWidth() <= 1.0f)
                return;

            const auto pos = e.position;
            gestureScreen_ = e.getScreenPosition();

            if (activePower_ >= 0)
            {
                // Vital scales a power drag by 9 so the full -1..1 range is a
                // ninth of the height; the same feel is kept, because a power
                // that needs the whole box to reach the end is unusable.
                //
                // Which way is "up" depends on the segment, and that is the half
                // of vital's movePower() that copying its constant alone loses:
                // a power bends the curve in t (futils::powerScale), while the
                // drawn height is from + t * (to - from). Raising the power
                // lowers t, so the middle of the segment climbs while to > from
                // and sinks while to < from. Vital carries a per-segment
                // multiplier for exactly this (line_editor.cpp:245-246, and the
                // same flip again at :257-258 for the shifted case). Without it,
                // pulling the handle up bends a rising line *down* - the handle
                // walks away from the pointer, and only on the segments that run
                // the other way, which is what makes it look like a stray sign.
                const bool rising = (size_t) (activePower_ + 1) < points_.size()
                                    && points_[(size_t) activePower_].second
                                         > points_[(size_t) activePower_ + 1].second;
                const float dy = (pos.y - powerDragStart_.y) / plot_.getHeight();
                const float towards = rising ? 1.0f : -1.0f;
                line_->setPower (activePower_,
                                 juce::jlimit (-1.0f, 1.0f,
                                               powerDragStartPower_ + towards * dy * 9.0f));
                commit();
                return;
            }

            if (activePoint_ < 0)
                return;

            const int last = (int) points_.size() - 1;
            float x = juce::jlimit (0.0f, 1.0f, (pos.x - plot_.getX()) / plot_.getWidth());
            // Same mapping as the drawing and as mouseDoubleClick, so a handle follows
            // the pointer rather than its reflection about the middle of the plot.
            const float y = juce::jlimit (0.0f, 1.0f,
                                          (pos.y - plot_.getY()) / plot_.getHeight());

            // The two ends stay on their edges and no point passes its
            // neighbour: the engine indexes points by order and reads them in
            // that order, so an out-of-order pair is a segment that runs backwards
            // and a curve with nothing drawn between its corners.
            if (activePoint_ == 0)
                x = 0.0f;
            else if (activePoint_ == last)
                x = 1.0f;
            else
                x = juce::jlimit (points_[(size_t) activePoint_ - 1].first + 0.005f,
                                  points_[(size_t) activePoint_ + 1].first - 0.005f, x);

            line_->setPoint (activePoint_, { x, y });
            commit();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            traceGesture ("up", e);
            activePoint_ = activePower_ = -1;
            repaint();
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            if (line_ == nullptr || points_.empty())
                return;

            const int hover = hitPoint (e.position) >= 0
                                  || hitPower (e.position) >= 0 ? 1 : 0;
            if (hover != hover_)
            {
                hover_ = hover;
                setMouseCursor (hover ? juce::MouseCursor::DraggingHandCursor
                                      : juce::MouseCursor::PointingHandCursor);
            }
        }

    private:
        // Points come from the engine in point space: x along the cycle, y up.
        void readCurve()
        {
            points_.clear();
            curve_.clear();

            const int count = line_->getNumPoints();
            points_.reserve ((size_t) juce::jmax (0, count));
            for (int i = 0; i < count; ++i)
                points_.push_back (line_->getPoint (i));

            // getBuffer() is buffer_ + 1, and render() writes 1 - y into
            // buffer_[i + 1], so the buffer holds each sample's height measured
            // from the bottom - the orientation a GL renderer with y up wants.
            // Point space measures the same quantity from the top, so this one
            // subtraction brings the curve back into the space points_ lives in,
            // and the drawing and the handles then share one mapping each.
            const vital::mono_float* buffer = line_->getBuffer();
            const int resolution = line_->resolution();
            if (buffer != nullptr && resolution > 1)
            {
                curve_.reserve ((size_t) resolution);
                for (int i = 0; i < resolution; ++i)
                    curve_.push_back (juce::jlimit (0.0f, 1.0f, 1.0f - buffer[i]));
            }
        }

        // The interpolation switch is a shape property rather than a parameter:
        // it selects the interpolation LineGenerator renders with - the same
        // smoothTransition the engine applies to a value - and it travels in the
        // preset's "smooth" field. It is not this view's control any more; the
        // block's header row owns it (ModSourceDock::SmoothButton), which is
        // where Vital puts it too. Its edits still land here through the same
        // LineGenerator, and onChanged repaints this view.

        void commit()
        {
            if (line_ == nullptr)
                return;

            // render() is what the audio thread reads next block, so this is the
            // edit landing rather than a cache being refreshed.
            line_->render();
            afterEdit ("edit");
        }

        // What every edit owes once the engine holds the new shape: the read-back
        // the drawing is made of, the caption beside the switch, and the trail.
        void afterEdit (const char* tag)
        {
            readCurve();
            shownRender_ = line_->getRenderCount();
            setCaption (juce::String (points_.size()) + " PT"
                        + (line_->smooth() ? "  SMOOTH" : ""));
            repaint();

            // The edit trail. A drag is a dozen commits and the useful question
            // when one does not land is which of them never ran, which a
            // screenshot cannot answer - so every edit says what the engine now
            // holds, plot rectangle included. Nothing is written unless tracing
            // was asked for.
            traceEngine (tag);
        }

        // One line: where the plot is, and what the engine holds underneath it.
        // Read out of LineGenerator rather than from points_, so a line written
        // after an edit is a read-back rather than a copy of what was drawn.
        void traceGesture (const char* what, const juce::MouseEvent& e) const
        {
            if (! moddrag::traceEnabled() || line_ == nullptr || ! isShowing())
                return;

            const auto at = e.getScreenPosition();
            moddrag::trace (juce::String ("gesture     ") + what
                            + "  clicks " + juce::String (e.getNumberOfClicks())
                            + "  dragged " + (e.mouseWasDraggedSinceMouseDown() ? "yes" : "no")
                            + "  held " + juce::String (e.getLengthOfMousePress()) + "ms"
                            + "  at " + juce::String (at.x) + " " + juce::String (at.y));
        }

        void traceEngine (const juce::String& tag) const
        {
            if (! moddrag::traceEnabled() || line_ == nullptr || ! isShowing())
                return;

            // Both corners, for the same reason as the handle census in the
            // envelope's view: `plot_` is in component units and the screen is
            // not, so at any size step but 100% a rect built from the component
            // size and a screen origin is wrong by the step. This line had no
            // reader yet, which is exactly why it was worth correcting before a
            // reader arrived and calibrated against it.
            const auto tl = localPointToGlobal (plot_.getTopLeft().roundToInt());
            const auto br = localPointToGlobal (plot_.getBottomRight().roundToInt());
            const auto plot = juce::Rectangle<int>::leftTopRightBottom (tl.x, tl.y, br.x, br.y);

            juce::String text (tag + "        screen "
                               + juce::String (plot.getX()) + " "
                               + juce::String (plot.getY()) + " "
                               + juce::String (plot.getWidth()) + " "
                               + juce::String (plot.getHeight())
                               + "  renders " + juce::String (line_->getRenderCount())
                               + "  points " + juce::String (line_->getNumPoints())
                               + "  at " + juce::String (gestureScreen_.x)
                               + " " + juce::String (gestureScreen_.y));

            const int count = line_->getNumPoints();
            for (int i = 0; i < count; ++i)
            {
                const auto pt = line_->getPoint (i);
                text += "  pt" + juce::String (i) + " " + juce::String (pt.first, 5)
                      + " " + juce::String (pt.second, 5);
            }

            for (int i = 0; i + 1 < count; ++i)
                text += "  pw" + juce::String (i) + " " + juce::String (line_->getPower (i), 5);

            moddrag::trace (text);
        }

        juce::Point<float> pointCentre (int i, juce::Rectangle<float> r) const
        {
            // Top-down, like yAt(): the handle sits on the corner it belongs to.
            const auto& pt = points_[(size_t) i];
            return { r.getX() + r.getWidth() * pt.first,
                     r.getY() + r.getHeight() * juce::jlimit (0.0f, 1.0f, pt.second) };
        }

        juce::Point<float> segmentCentre (int i, juce::Rectangle<float> r) const
        {
            const float x = 0.5f * (points_[(size_t) i].first + points_[(size_t) i + 1].first);
            const int n = (int) curve_.size();
            if (n <= 0)
                return { r.getX() + r.getWidth() * x, r.getCentreY() };

            const size_t k = (size_t) juce::jlimit (0, n - 1, juce::roundToInt (x * (float) (n - 1)));
            // The power handle rides the curve, so it uses the curve's mapping.
            return { r.getX() + r.getWidth() * x,
                     r.getY() + r.getHeight() * juce::jlimit (0.0f, 1.0f, curve_[k]) };
        }

        int hitPoint (juce::Point<float> pos) const
        {
            if (curve_.empty())
                return -1;

            constexpr float kGrab = 9.0f;
            int best = -1;
            float bestDistance = kGrab;
            for (size_t i = 0; i < points_.size(); ++i)
            {
                const float d = pointCentre ((int) i, plot_).getDistanceFrom (pos);
                if (d < bestDistance)
                {
                    bestDistance = d;
                    best = (int) i;
                }
            }
            return best;
        }

        int hitPower (juce::Point<float> pos) const
        {
            if (curve_.empty())
                return -1;

            constexpr float kGrab = 8.0f;
            int best = -1;
            float bestDistance = kGrab;
            for (size_t i = 0; i + 1 < points_.size(); ++i)
            {
                const float d = segmentCentre ((int) i, plot_).getDistanceFrom (pos);
                if (d < bestDistance)
                {
                    bestDistance = d;
                    best = (int) i;
                }
            }
            return best;
        }

        void showMenu (int point, juce::Point<int> screenAt)
        {
            juce::PopupMenu menu;
            if (point > 0 && point < (int) points_.size() - 1)
            {
                menu.addItem (1, "Remove this point");
                menu.addSeparator();
            }
            menu.addItem (2, "Flip horizontal");
            menu.addItem (3, "Flip vertical");
            menu.addSeparator();
            menu.addItem (4, "Reset every power");

            //  At the click, not at the view's top-left corner: this view is
            //  most of the page, and a menu that opened 400px away from the
            //  point that was right-clicked read as belonging to something else.
            osui::menu::showAt (menu, *this, screenAt,
                                [this, point] (int result)
                                {
                                    if (result == 0 || line_ == nullptr)
                                        return;

                                    if (result == 1)
                                        line_->removePoint (point);
                                    else if (result == 2)
                                        line_->flipHorizontal();
                                    else if (result == 3)
                                        line_->flipVertical();
                                    else if (result == 4)
                                        for (int i = 0; i < line_->getNumPoints(); ++i)
                                            line_->setPower (i, 0.0f);

                                    commit();
                                });
        }

        // The caption row, in two halves: the text the base class used to draw, and
        // the switch it had nowhere to put. Both are computed from the engine at
        // paint time rather than from a cached string, so a preset load that flips
        // smooth shows up on the next frame without being wired for.
        juce::String captionText() const
        {
            const int count = line_ != nullptr ? line_->getNumPoints() : 0;
            return juce::String (count) + " PT"
                   + (line_ != nullptr && line_->smooth() ? "  SMOOTH" : "");
        }

        // The click target is the whole header-row slot, not the drawn box
        // inside it: the glyph is the smallest thing on the panel and there is
        // no reason to make its control smaller than the slot that holds it.
        // (The button lives in the dock's block header - see
        // ModSourceDock::SmoothButton.)

        LineGenerator* line_ = nullptr;
        int lfo_ = 0;
        std::vector<std::pair<float, float>> points_;
        std::vector<float> curve_;
        int shownRender_ = -1;
        float phase_ = -1.0f;        // the engine's cycle position, -1 when idle
        SweepTrail trail_;           // what the playhead has already swept
        // Where the gesture said it was, in screen coordinates. An edit that
        // lands at the wrong place and an edit that never arrived look identical
        // from the shape alone; the position is the part a test that posts mouse
        // messages can get wrong, so it is written down next to the result.
        juce::Point<int> gestureScreen_ { -1, -1 };
        int activePoint_ = -1;
        int activePower_ = -1;
        int hover_ = 0;
        juce::Point<float> powerDragStart_;
        float powerDragStartPower_ = 0.0f;
    };

    // ========================================================================
    //  The sample editor's edit, in and out of the engine.
    //
    //  The edit is stored inside the sample (vital::Sample) so that it travels
    //  with the preset - see the OpenSynth fork patch note on that struct. The
    //  engine cannot include a juce-side header, so the two copies of the seven
    //  numbers exist; these two functions are the only place they are
    //  translated, and they are deliberately next to each other. A second
    //  conversion somewhere else is how the picture and the file start
    //  disagreeing, which is the one thing SampleEdit.h was written to prevent.
    // ========================================================================
    //  The seven numbers, engine-side, in one place. Two callers below differ
    //  only in which zone they aim at, and a copy of this mapping next to each
    //  is exactly the "two copies of the same mapping" this file exists to
    //  prevent.
    inline osui::sampleedit::Edit fromEngineEdit (const vital::Sample::Edit& edit)
    {
        osui::sampleedit::Edit out;
        out.in       = edit.in;
        out.out      = edit.out;
        out.fadeIn   = edit.fade_in;
        out.fadeOut  = edit.fade_out;
        out.levelDb  = edit.level_db;
        out.curveIn  = edit.curve_in;
        out.curveOut = edit.curve_out;
        return out;
    }

    inline vital::Sample::Edit toEngineEdit (const osui::sampleedit::Edit& e)
    {
        vital::Sample::Edit edit;
        edit.in       = e.in;
        edit.out      = e.out;
        edit.fade_in  = e.fadeIn;
        edit.fade_out = e.fadeOut;
        edit.level_db = e.levelDb;
        edit.curve_in  = e.curveIn;
        edit.curve_out = e.curveOut;
        return edit;
    }

    //  The *selected* zone's edit - the one the editor is showing a picture of.
    inline osui::sampleedit::Edit editFromEngine (const vital::Sample* sample)
    {
        if (sample == nullptr)
            return {};
        return fromEngineEdit (sample->getEdit());
    }

    inline void editToEngine (vital::Sample* sample, const osui::sampleedit::Edit& e)
    {
        if (sample == nullptr)
            return;
        sample->setEdit (toEngineEdit (e));
    }

    //  The same write aimed at one named row. The editor's list can change the
    //  trim of a zone it has not selected, and routing that through setEdit
    //  would mean moving the selection first - which scrolls the table under the
    //  mouse. See Sample::setZoneEdit.
    inline void zoneEditToEngine (vital::Sample* sample, int index,
                                  const osui::sampleedit::Edit& e)
    {
        if (sample == nullptr)
            return;
        sample->setZoneEdit (index, toEngineEdit (e));
    }

    // ========================================================================
    //  The zone table, in and out of the engine.
    //
    //  Read-only, and a snapshot rather than a view: the engine replaces the
    //  whole table on every change, so a handle into it describes a table that
    //  has already been swapped away. Writes go through the engine's own
    //  setters (Sample::addZone / setZoneRange / setZoneRoot / setZoneGain /
    //  setZoneName / setZoneEdit), one call each, rather than through an edit of
    //  this struct - the engine is the one that has to keep the key map and the
    //  play windows consistent with the table, and a table edited here would be
    //  a second opinion about that.
    // ========================================================================
    inline osui::sampleedit::ZoneTable zonesFromEngine (const vital::Sample* sample)
    {
        osui::sampleedit::ZoneTable table;
        if (sample == nullptr)
            return table;

        table.selected = sample->selectedZone();
        const int n = sample->zoneCount();
        table.rows.reserve ((size_t) juce::jmax (0, n));

        for (int i = 0; i < n; ++i)
        {
            const vital::Sample::Zone& z = sample->zone (i);
            osui::sampleedit::ZoneRow r;
            r.name     = juce::String (z.name);
            r.lowKey   = z.low_key;
            r.highKey  = z.high_key;
            r.root     = z.root;
            r.gain     = z.gain > 0.0f
                       ? juce::Decibels::gainToDecibels (z.gain)
                       : osui::sampleedit::kMinDb;
            r.edit     = fromEngineEdit (z.edit);

            // "Has audio" is asked of the sample's length rather than of a flag:
            // addZone gives a new row the shared silent buffer, which is a valid
            // pointer at a length of nothing, so length is the difference
            // between "silent because empty" and "silent because quiet".
            r.pcmLength = sample->zoneSampleLength (i);
            r.pcmRate   = sample->zoneSampleRate (i);
            r.hasSample = r.pcmLength > 0;
            table.rows.push_back (std::move (r));
        }
        return table;
    }

    // ========================================================================
    //  The zone list, opened from the bar's [n/m] pill.
    //
    //  Self-drawn, and for the reason spelled out at TtwtPrompt above: a menu
    //  added to the desktop does not inherit the editor's LookAndFeel, so either
    //  a juce::PopupMenu or a CallOutBox would come up in the stock V4 light skin
    //  over a near-black panel. Being a child of the view also means it dies with
    //  the view rather than outliving it.
    //
    //  It takes the mouse over the whole picture while it is open, which is the
    //  point rather than a side effect: a click outside the list is how a popup
    //  is dismissed, and a component that took only the list would let that same
    //  click fall through to the waveform - where it would drop a file onto the
    //  very sample the list was describing. Contrast ZoneRangeBar, which does the
    //  opposite for the opposite reason: that one is permanent, so it has to give
    //  every pixel it does not draw back to the keyboard underneath it.
    // ========================================================================
    class ZonePicker : public juce::Component
    {
    public:
        struct Entry
        {
            juce::String name;
            bool hasAudio = false;
        };

        explicit ZonePicker (ostheme::ThemeColour accent) : accent_ (accent)
        {
            setInterceptsMouseClicks (true, false);
            setVisible (false);
        }

        //  The row that was picked. Never fired for the row that was already
        //  current - selecting the zone you are already on is a write with
        //  nothing to write, and it would close the list for no reason.
        std::function<void (int)> onPick;

        //  `anchor` is in this component's coordinates, which are the view's:
        //  this covers the view, so the two agree by construction.
        void open (juce::Rectangle<int> anchor, juce::Array<Entry> entries, int selected)
        {
            anchor_   = anchor;
            entries_  = std::move (entries);
            selected_ = juce::jlimit (0, juce::jmax (0, entries_.size() - 1), selected);
            hover_    = -1;

            setVisible (true);
            toFront (false);
            publishRows();
            repaint();
        }

        void close() { setVisible (false); }
        bool isOpen() const { return isVisible(); }

    private:
        static constexpr int kRowH  = 21;
        static constexpr int kPad   = 5;
        static constexpr int kWidth = 168;

        juce::Rectangle<int> panelBounds() const
        {
            const int h = kPad * 2 + entries_.size() * kRowH;

            //  Under the pill unless under the pill does not fit. A list whose
            //  last rows are past the bottom of the picture is a list whose last
            //  rows cannot be clicked, and flipping it above the pill is the
            //  whole fix.
            int y = anchor_.getBottom() + 3;
            if (y + h > getHeight())
                y = juce::jmax (0, anchor_.getY() - 3 - h);

            int x = anchor_.getX();
            if (x + kWidth > getWidth())
                x = juce::jmax (0, getWidth() - kWidth);

            return { x, y, kWidth, h };
        }

        juce::Rectangle<int> rowBounds (int i) const
        {
            const auto panel = panelBounds();
            return { panel.getX() + kPad, panel.getY() + kPad + i * kRowH,
                     kWidth - kPad * 2, kRowH };
        }

        int rowAt (juce::Point<int> p) const
        {
            for (int i = 0; i < entries_.size(); ++i)
                if (rowBounds (i).contains (p))
                    return i;

            return -1;
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

            const auto panel = panelBounds().toFloat();
            g.setColour (osui::kPageBg.withAlpha (0.97f));
            g.fillRoundedRectangle (panel, 4.0f);
            g.setColour (accent_.withAlpha (0.65f));
            g.drawRoundedRectangle (panel.reduced (0.5f), 4.0f, 1.0f);

            for (int i = 0; i < entries_.size(); ++i)
            {
                const bool current = (i == selected_);

                if (current || i == hover_)
                {
                    g.setColour (accent_.withAlpha (current ? 0.22f : 0.12f));
                    g.fillRoundedRectangle (rowBounds (i).toFloat(), 3.0f);
                }

                auto r = rowBounds (i).reduced (6, 0);

                //  Numbered the way the pill counts, because the number is what
                //  the user read - "[2/3]" and a list of three names with no
                //  numbers would leave them counting rows themselves.
                g.setColour (current ? osui::kHeadingText : osui::kBodyText);
                g.setFont (osui::labelFont (10.5f));
                g.drawText (juce::String (i + 1) + "   "
                              + (entries_[i].name.isEmpty() ? juce::String ("(unnamed)")
                                                            : entries_[i].name),
                            r, juce::Justification::centredLeft, true);

                //  Filled for a zone that holds audio, hollow for one that does
                //  not - the same pair the zone map's rows use, so "this row is
                //  empty" reads the same in both places. The answer comes from
                //  the zone's sample length rather than a flag; see the note in
                //  zonesFromEngine for why length is the fact and a flag is not.
                const float cx = (float) r.getRight() - 7.0f;
                const float cy = (float) r.getCentreY();
                if (entries_[i].hasAudio)
                {
                    g.setColour (accent_);
                    g.fillEllipse (cx - 3.0f, cy - 3.0f, 6.0f, 6.0f);
                }
                else
                {
                    g.setColour (osui::kBodyText.withAlpha (0.35f));
                    g.drawEllipse (cx - 3.0f, cy - 3.0f, 6.0f, 6.0f, 1.0f);
                }
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int row = rowAt (e.getPosition());
            if (row == hover_)
                return;

            hover_ = row;
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const int row = rowAt (e.getPosition());

            //  Hidden before the callback, not after: the callback reloads the
            //  picture underneath, and a list still on screen while that happens
            //  is a list describing a zone table that has already changed.
            close();

            if (row >= 0 && row != selected_ && onPick != nullptr)
                onPick (row);
        }

        //  Rows in screen coordinates, because this is the thing a test has to
        //  click and there is no other way to say where a row is.
        void publishRows() const
        {
            if (! moddrag::traceEnabled() || ! isShowing())
                return;

            //  Converted through the parent chain, not offset by a screen
            //  origin: the rows are laid out in component units, and at 75% they
            //  cover three quarters of the distance the old arithmetic claimed -
            //  a test aiming at a row would have hit a different row.
            auto toScreen = [&] (juce::Rectangle<int> r)
            {
                const auto tl = localPointToGlobal (r.getTopLeft());
                const auto br = localPointToGlobal (r.getBottomRight());
                return juce::Rectangle<int>::leftTopRightBottom (tl.x, tl.y, br.x, br.y);
            };

            moddrag::trace ("zonepicker panel " + toScreen (panelBounds()).toString());

            for (int i = 0; i < entries_.size(); ++i)
                moddrag::trace ("zonepicker row " + juce::String (i) + " "
                                + toScreen (rowBounds (i)).toString());
        }

        ostheme::ThemeColour accent_;
        juce::Array<Entry> entries_;
        juce::Rectangle<int> anchor_;
        int selected_ = 0;
        int hover_ = -1;
    };

    // ========================================================================
    //  Loaded noise sample.
    //  The noise layer is a sample, not a wavetable, and a preset only names the
    //  file - so the useful facts are which file actually loaded, how long it is
    //  and its envelope. A reference that could not be resolved leaves the
    //  engine's empty sample, and the caption says so instead of drawing nothing.
    // ========================================================================
    class SampleView : public EngineView,
                       public juce::FileDragAndDropTarget
    {
    public:
        explicit SampleView (ErraSynthAudioProcessor& p) : EngineView (p, kAccentOsc)
        {
            setTooltip ("The noise layer's sample, loaded from outside the preset");

            // The name strip is made of child zones, and the base class turns
            // clicks off for children as well as for itself - a picture whose
            // only interactive part is the bar along its top edge needs the
            // second argument left on. The first flag is what resized() turns on
            // for the boxes big enough to carry the editor, and only for those.
            setInterceptsMouseClicks (false, true);
            addAndMakeVisible (bar_);
            bar_.onPrev = [this] { stepSample (-1); };
            bar_.onNext = [this] { stepSample (1); };
            bar_.onBrowse = [this] { browseSamples(); };
            bar_.onZones = [this] { if (onZones) onZones(); };
            bar_.onZoneSlot = [this] { openZonePicker(); };
            //  The editor's two controls, in the strip rather than over the
            //  picture. The callbacks are unchanged - only where the rectangles
            //  are has moved, which is why the gestures reading them did not.
            //
            //  The export keeps the gate the picture's hit test used to carry:
            //  the crosshair is drawn greyed when there is no file behind the
            //  sample, and a drag off a greyed control has to do nothing rather
            //  than bake a file out of a sample that has none.
            bar_.onReset = [this] { resetEdit(); };
            bar_.onExportDrag = [this] { if (canExport()) startExportDrag(); };
            bar_.setZoneTooltips ("Previous sample", "Sample list", "Next sample");

            //  A child rather than a desktop window, and invisible until the
            //  pill is pressed - see the note above the class. Added last so it
            //  is over the bar as well as over the picture: the pill that opened
            //  it is inside the bar, and a list drawn under the thing that asked
            //  for it reads as a rendering fault.
            addChildComponent (picker_);
            picker_.onPick = [this] (int index) { selectZone (index); };

            syncFromEngine();
        }

        // Fired by the name pill's zone dot. The editor wires this to
        // openZoneOverlay() - the view cannot own that overlay, because the
        // overlay fills the whole window and the editor is what fills it.
        std::function<void()> onZones;

        // Whether the bar carries the zone dot is the *host page's* call, not
        // this view's. It used to be turned on unconditionally in the
        // constructor, which is wrong the moment the view is reused: the REC
        // page shows a recorded take and has no zone table behind it, so it
        // inherited a control whose callback nobody had set - it drew, and
        // clicking it did nothing. Default stays off; the SAMPLE page opts in.
        void setZonesDotVisible (bool shouldShow)
        {
            bar_.setZonesVisible (shouldShow);
        }

        //  Whether the name strip carries the editor's own two controls - the
        //  reset glyph and the export crosshair. Off by default and turned on by
        //  the page that has an editor under the strip, exactly like the zone dot
        //  above and for the same reason: this view is also the REC page's take
        //  and the OSC train's 58px picture, and a take is not a file on disk
        //  that can be pulled out into a host.
        void setEditActionsVisible (bool shouldShow)
        {
            bar_.setActionsVisible (shouldShow);
            refreshBarActions();
        }

        // ---- the zone table, in the waveform's own rectangle ---------------
        //  The SAMPLE page's zone map used to be a sheet over the whole window:
        //  the dot opened it, Escape closed it, and for as long as it was up,
        //  the page it belonged to was gone. It is now the other face of this
        //  picture instead - the dot flips the rectangle the waveform fills over
        //  to the table and back, and everything around it (the name strip, the
        //  caption, PLAYBACK, the dock, the piano) stays exactly where it was.
        //  Nothing is opened and nothing is closed, which is what makes "where
        //  did my sample page go" a question that cannot be asked.
        //
        //  This view does not own it and does not know its type. The overlay
        //  needs this header - zonesFromEngine lives here - so a Visualisers.h
        //  that named SampleZoneOverlay would be an include cycle; a
        //  juce::Component* and a rectangle are all this end has to know.
        //
        //  The area is plot_ and not waveArea(): the action strip and the time
        //  ruler are the *waveform's* furniture, and neither means anything over
        //  a table - the table brings its own keyboard, and it is the thing that
        //  wants the height.
        juce::Rectangle<int> zoneViewArea() const { return plot_.toNearestInt(); }

        void setZoneView (juce::Component* view)
        {
            if (zoneView_ == view)
                return;

            if (zoneView_ != nullptr)
                removeChildComponent (zoneView_);

            zoneView_ = view;

            if (zoneView_ != nullptr)
            {
                //  Added after the bar and the picker, so it sits over the
                //  grips - which are painted rather than being children, and a
                //  grip drawn on top of the table would be a handle for an
                //  envelope the table is not showing.
                addAndMakeVisible (zoneView_);
                zoneView_->setVisible (zoneViewOn_);
                zoneView_->toFront (false);
                layoutZoneView();
            }
        }

        bool zoneViewOn() const { return zoneViewOn_; }

        //  Not merely a repaint. The waveform's own bar and grips have to stop
        //  being drawn *and* stop answering, and the size gate in resized() is
        //  the one place that decides both together - see the note on canEdit.
        void setZoneViewOn (bool on)
        {
            if (zoneViewOn_ == on)
                return;

            zoneViewOn_ = on;

            if (zoneView_ != nullptr)
                zoneView_->setVisible (on);

            //  The dot and the face are one fact, so they are set in one place.
            //  A lit dot over a waveform, or a dark one over a table, is exactly
            //  the bug this line exists to make impossible.
            bar_.setZoneDotOn (on);

            resized();
            repaint();
        }

        //  Where the table goes: the picture's own rectangle, re-stated on every
        //  layout. Separate from setZoneView() because the two questions are
        //  separate - "which component" is answered once, "where" is answered
        //  again on every resize.
        void layoutZoneView()
        {
            if (zoneView_ != nullptr)
                zoneView_->setBounds (zoneViewArea());
        }

        //  Neither of these is owned here. The editor builds the table, hands it
        //  over and keeps the unique_ptr; this view is only the rectangle it
        //  lives in, which is what lets it be told about it with a bare pointer
        //  and no #include.
        juce::Component* zoneView_ = nullptr;
        bool zoneViewOn_ = false;

        // ---- a recorded take instead of the engine's sample -----------------
        //  The REC page records the synth's own output and then wants the same
        //  editor the SAMPLE page has. Rather than a second copy of eight grips
        //  and one envelope - which is the way to get two editors that disagree
        //  about what a fade means - the view is handed the audio and stops
        //  asking the engine for anything.
        //
        //  Only three things changed source: the peaks, the caption and the
        //  decoded audio. The grips, the snapping, the bake and the export drag
        //  are the same code, which is the whole reason this mode exists.
        //
        //  The edit stays the view's. The page reads it back through edit()
        //  rather than keeping a copy, so "what the picture shows" and "what
        //  gets baked" cannot drift apart here either.
        void setTake (juce::AudioBuffer<float> audio, double sampleRate, const juce::String& name)
        {
            takeMode_ = true;
            takeName_ = name;
            pcmZone_ = -1;                 // not the engine's: nothing to stale-check
            pcmVersion_ = -1;

            // Out of live mode, if it was ever in it. The buffer the picture was
            // reading belongs to the recorder and the take arriving here is the
            // copy this view owns from now on - and the pointers are dropped
            // rather than kept so that a later clearLiveTake() cannot put the
            // picture back to a recording that has already been handed over.
            liveLeft_ = nullptr;
            liveRight_ = nullptr;
            liveSamples_ = 0;
            pcm_.buffer = std::move (audio);
            pcm_.sampleRate = sampleRate;
            edit_.reset();                 // a new take is a new file

            shownLength_ = pcm_.length();
            shownRate_ = (int) sampleRate;
            shownName_ = name;

            buildPeaks (pcm_.buffer, 0);
            boost_.clear();
            resized();                     // the bar's visibility depends on the mode
            refreshBarName();
            refreshCaption();
            publishEditRects (true);
            repaint();

            if (moddrag::traceEnabled())
                moddrag::trace ("rectake name " + name
                                + " samples=" + juce::String (pcm_.length())
                                + " rate=" + juce::String (shownRate_));
        }

        // Back to the engine's sample. The page calls this when a take is
        // discarded, so a view that has been in take mode is not left drawing a
        // buffer the engine knows nothing about.
        void clearTake()
        {
            if (! takeMode_)
                return;

            takeMode_ = false;
            takeName_ = {};
            invalidatePcm();
            shownLength_ = -1;
            shownRate_ = -1;
            shownName_ = {};
            peaks_.clear();
            boost_.clear();
            edit_ = editFromEngine (proc_.engine().getSample());
            resized();
            syncFromEngine();
            repaint();
        }

        bool hasTake() const { return takeMode_ && pcm_.ok(); }

        // ---- a take that is still being recorded ---------------------------
        //  The other half of the REC page. Until now the page had nothing to
        //  show for the whole of a take: setTake() only runs once the recording
        //  is over, so a ten-second recording was ten seconds of the *engine's*
        //  sample sitting there pretending to be this one. The recorder now
        //  hands over its own buffer and the count that says how much of it is
        //  real, and the picture draws what has happened so far.
        //
        //  Three deliberate choices, each of which is a thing that would
        //  otherwise have to be discovered by looking at it:
        //
        //    - The axis is `limitSamples` - the recorder's own target - and not
        //      the length so far. A waveform that stretched to fill would slide
        //      under its own ruler as it grew, and the ruler would be renumbered
        //      thirty times a second. Fixed, the picture fills left to right and
        //      the seconds mean what they say. It is also the same number the
        //      top bar's hairline counts to, so the two cannot disagree.
        //
        //    - The pointers are the recorder's, not a copy - see
        //      TakeRecorder::liveWritten for why that is safe and not merely
        //      cheap.
        //
        //    - Nothing here is interactive. The ends of a growing take are where
        //      the recording has got to, and a grip parked on a moving edge is a
        //      grip that cannot be aimed at. That falls out of the size gate in
        //      resized() being switched off in this mode, so the grips stop being
        //      drawn, stop being hit-tested and stop being published together
        //      rather than in three places that could drift apart.
        //
        //  `pcm_` is left alone, which is what keeps hasTake() false: a live take
        //  is not a clip, so a TO SAMPLE pressed mid-roll still gets "record
        //  something first" rather than half a take with no name.
        void setLiveTake (const float* left, const float* right, int channels,
                          int samples, int limitSamples, double sampleRate,
                          const juce::String& name)
        {
            const bool entering = ! live();

            takeMode_ = true;              // the periodic sync stops reading the engine
            takeName_ = name;
            pcmZone_ = -1;                 // not the engine's, and it will be a different row
            pcmVersion_ = -1;
            liveLeft_  = left;
            liveRight_ = (channels > 1) ? right : left;
            liveSamples_ = juce::jmax (0, samples);

            shownLength_ = juce::jmax (1, limitSamples);
            shownRate_ = (int) sampleRate;
            shownName_ = name;

            buildLivePeaks (channels);

            // The trail is a fact about the last second of *playback*; there is
            // no playback of a take that is still arriving, and a stale boost
            // array of the wrong length would also be indexed below.
            boost_.clear();

            if (entering)
            {
                edit_.reset();
                resized();                 // the grips go away with the size gate
            }

            refreshBarName();
            refreshCaption();
            repaint();
        }

        //  Leaves live mode. Called when a take ends *without* producing one
        //  (the synth was silent, so there is nothing to hand over) - the path
        //  that produces a take goes through setTake, which clears this itself.
        //
        //  What it leaves behind depends on what was on screen before the
        //  recorder took the picture over, and pcm_ is the whole of that answer:
        //  an earlier take is still in it, so the picture is put back to the
        //  take rather than left as a blank rectangle or as the engine's sample.
        void clearLiveTake()
        {
            if (! live())
                return;

            liveLeft_ = nullptr;
            liveRight_ = nullptr;
            liveSamples_ = 0;
            peaks_.clear();
            boost_.clear();

            if (pcm_.ok())
            {
                shownLength_ = pcm_.length();
                shownRate_ = (int) pcm_.sampleRate;
                shownName_ = takeName_;
                buildPeaks (pcm_.buffer, 0);
            }
            else
            {
                takeMode_ = false;
                takeName_ = {};
                shownLength_ = -1;
                shownRate_ = -1;
                shownName_ = {};
            }

            resized();
            refreshBarName();
            refreshCaption();

            if (! takeMode_)
                syncFromEngine();          // and the engine's sample is back

            repaint();

            if (moddrag::traceEnabled())
                moddrag::trace ("rectake live-cleared restored=" + juce::String (takeMode_ ? 1 : 0));
        }

        bool live() const { return liveLeft_ != nullptr || liveRight_ != nullptr; }

        // ---- the zone list, for the page that shows one ----------------------
        //  A snapshot, not a view into the engine: every zone edit replaces the
        //  whole table (vital::Sample::Bank; docs/SAMPLER_ZONE_PLAN.md 3.9), so
        //  a live handle would describe a table that has already been swapped
        //  away. Rebuilt on the periodic sync - see the members at the bottom of
        //  this class for when.
        const sampleedit::ZoneTable& zoneTable() const { return zones_; }

        //  Move the engine's selection. False when there is no such zone, so a
        //  caller learns "no zone 3" from the return value rather than by reading
        //  zoneTable() first and reasoning about a race that does not exist here
        //  - both are message-thread facts, like the selection itself.
        bool selectZone (int index)
        {
            auto* sample = proc_.engine().getSample();
            if (sample == nullptr || index < 0 || index >= sample->zoneCount())
                return false;

            sample->selectZone (index);
            // Which zone is selected is what decides which edit the engine hands
            // back (Sample::getEdit reads the selected zone), so the picture has
            // to follow in this same call: getVersion() does not move for a
            // selection change, and syncFromEngine's "a new sample" branch is
            // otherwise the only thing that pulls the edit again.
            pullEditFromEngine();
            syncFromEngine();
            repaint();
            return true;
        }

        //  The list the [n/m] pill opens. Built from the same snapshot the bar's
        //  counter and the zone map read (zones_), so the three cannot disagree
        //  about how many rows there are or which one is current - a list built
        //  by asking the engine again would be a fourth opinion on the same fact.
        void openZonePicker()
        {
            const auto slot = bar_.zoneSlotBounds();
            if (slot.isEmpty() || zones_.count() <= 1)
                return;

            juce::Array<ZonePicker::Entry> entries;
            for (int i = 0; i < zones_.count(); ++i)
            {
                ZonePicker::Entry e;
                e.name     = zones_.rows[(size_t) i].name;
                e.hasAudio = zones_.rows[(size_t) i].hasSample;
                entries.add (e);
            }

            //  The pill's rectangle is the bar's, and the picker covers the view,
            //  so the bar's own offset is the whole conversion.
            picker_.open (slot.translated (bar_.getX(), bar_.getY()), entries, zones_.selected);
        }

        // What the picture is showing, which is also what the bake writes.
        const sampleedit::Edit& edit() const { return edit_; }

        // The audio under the editor, for the page that owns the take: it needs
        // it to hand the clip to the engine's sample slot without going back
        // through a file.
        const juce::AudioBuffer<float>& takeAudio() const { return pcm_.buffer; }
        double takeRate() const { return pcm_.sampleRate; }
        const juce::String& takeName() const { return takeName_; }

        // The strip is only worth its 17 pixels when the view has the height to
        // spare. In the OSC train's SMP tab the whole view is 58px tall, where
        // the bar would take a third of it and leave the picture a sliver - so
        // those columns get the waveform alone.
        void resized() override
        {
            // A take has no folder behind it, so the strip's two arrows would be
            // arrows into nothing. The name it would have shown is on the page
            // that owns the take, and in the caption.
            const bool showBar = ! takeMode_
                              && getHeight() >= kBarMinHeight && getWidth() >= kBarMinWidth;
            bar_.setVisible (showBar);
            topInset_ = showBar ? kBarHeight + 2 : 0;

            //  The caption's words depend on whether the bar above already spells
            //  the sample out, so a layout that crosses the bar's size threshold
            //  has to re-ask. In practice this fires once, when a page first gets
            //  its size - the same view never changes home.
            if (showBar != barShown_)
            {
                barShown_ = showBar;
                refreshCaption();
            }

            //  The name bar above spells the sample out in its own plate, so the
            //  caption under it is a note about the audio rather than the name of
            //  the panel - see EngineView::setCaptionMuted. Tied to the bar
            //  rather than set by the page that happens to hold this view,
            //  because "the name is already written above" is exactly what
            //  having a bar means: the OSC train's 58px picture has no bar and
            //  so keeps the loud caption it has no other title to replace.
            setCaptionMuted (showBar);

            auto r = getLocalBounds().reduced (3);
            if (showBar)
            {
                bar_.setBounds (r.removeFromTop (kBarHeight));
                r.removeFromTop (osui::metrics::kGapHair);
            }
            //  The row is kept even while the caption is empty, which is the
            //  SAMPLE page's idle state: reserving it means the first pixel of a
            //  trim drag - the first thing the row ever has to say - does not drop
            //  the whole waveform 11px under the cursor that is dragging it.
            if (captionVisible_ && (barShown_ || caption_.isNotEmpty()))
                r.removeFromTop ((int) kCaptionH);
            plot_ = r.toFloat();

            // The editor turns itself on with the room, not with the page. The
            // same view is the OSC train's SMP tab at 58px, where eight grips
            // would be the whole picture and every drag would be a guess; there
            // the waveform stays what it has always been - a readout. Size is the
            // switch rather than a flag set by the caller because neither home
            // knows the other exists, and a dock tile that hosts a picture
            // tomorrow should not have to learn about this one either.
            //
            // The one caller-set exception is a take still being recorded, and it
            // is not really one: the ends of a growing take are wherever the
            // recorder has got to, so there is nothing to draw a grip on. Putting
            // it through this gate rather than through a second flag is what keeps
            // "the grips are not drawn", "the grips are not hit-tested" and "the
            // grips are not published to the trace" the same decision.
            //  The zone table takes the picture, so the waveform's own editor
            //  stands down for exactly as long as it is up. One condition, so
            //  that "the grips are not drawn", "the grips are not hit-tested"
            //  and "the grips are not published" stay the same decision - the
            //  same reason the live-take case is written here rather than as a
            //  flag set from outside.
            const bool canEdit = plot_.getHeight() >= kEditMinHeight
                              && plot_.getWidth()  >= kEditMinWidth
                              && ! live()
                              && ! zoneViewOn_;
            if (canEdit != interactive_)
            {
                interactive_ = canEdit;
                setInterceptsMouseClicks (canEdit, true);
                if (! canEdit)
                {
                    hover_ = Grip::none;
                    //  The pointer is most likely still down over the picture
                    //  when this flips - the zone table is opened by a click,
                    //  and the waveform stops taking clicks here - so the
                    //  release that would have stopped the audition is one this
                    //  component will never see.
                    stopPreview();
                }
                else
                    publishEditRects (true);
            }

            //  The picker is the whole picture, because that is the area a click
            //  outside the list has to be caught in - see the note on the class.
            //  Sized here rather than when it opens so a resize while it is up
            //  cannot leave part of the view outside it and clickable.
            picker_.setBounds (getLocalBounds());

            //  Last, because it is the one rectangle here that belongs to
            //  another component: the zone table fills the picture, and it can
            //  only be told where the picture is once plot_ has been worked out
            //  above. Cheap and idempotent when there is no table.
            layoutZoneView();
        }

        // The picture the waveform is drawn into: the plot, minus the time ruler
        // at the bottom when there is one. Every grip below is derived from this
        // rectangle and so is the drawing, which is the only reason a handle
        // cannot end up somewhere the sample is not.
        //
        //  It used to be 24px shorter than the plot, because the editor reserved
        //  an action strip across the top for its reset glyph and its export
        //  crosshair. The strip existed to keep those two away from the
        //  picture's top corner, where a zero-length fade parks its grip - and
        //  the measured cost of not having it was a press on the fade-out grip
        //  starting a file drag instead. Both controls are in the name strip
        //  now, above this rectangle rather than inside it, so the corner has
        //  one occupant again and the waveform has its 24px back.
        juce::Rectangle<float> waveArea() const
        {
            auto r = plot_;
            if (shownRate_ > 0 && shownLength_ > 0 && r.getHeight() >= kAxisMinPlotH)
                r = r.withTrimmedBottom (kAxisStrip);
            return r;
        }

        void syncFromEngine() override
        {
            // The grips go out first, ahead of the take-mode return below - the
            // order is the whole point. A take is exactly the view a test has to
            // be able to find, and every read underneath is skipped in that mode,
            // so publishing only from inside the block further down left the take
            // editor's rectangles with no writer on the periodic path at all: the
            // SAMPLE page's grips were published and the REC page's were not.
            // Cheap and self-throttling - publishEditRects() returns at once
            // unless 250ms have passed, and again unless the view is on screen.
            publishEditRects();

            // A take is not the engine's sample and none of the reads below
            // would find anything: setTake() put the peaks, the caption and the
            // pcm in place, and nothing in the engine can move them.
            //
            //  Except the audition. That is the one thing here that is *not* a
            //  read of the engine, and it is the whole of a take's playhead - a
            //  take drawn by setTake() had no moving highlight at all before
            //  this, because this early return skipped the only line that
            //  advances the trail. -1 (button up) is passed through on purpose:
            //  it is what lets the highlight decay instead of freezing.
            const float audition = proc_.samplePreviewPhase();

            if (takeMode_)
            {
                advanceTrail (audition);
                return;
            }

            // The playback position is read before every early return below.
            // The playhead has to keep moving on ticks where the sample itself
            // has not changed - that is the whole difference between a playhead
            // and a marker. Same readout, same packed encoding and same idle
            // value (-1) as the LFO views above.
            //
            //  Two sources, audition first: a held press puts PCM into the
            //  output without the engine knowing, so samplePhase() stays at its
            //  idle -1 for the whole of it and the highlight would never move.
            //  When the audition ends the engine's own phase takes over again on
            //  the next tick, which is the same line the note path has always
            //  used.
            const float phase = audition >= 0.0f ? audition : proc_.samplePhase();

            // The trail advances on every tick, for the same reason: a highlight
            // that only moved when the sample changed would sit still through
            // the whole of a held note.
            advanceTrail (phase);

            // A different sample is a different file, and an edit describes a
            // file. Two signals, because neither alone is enough: the path
            // catches a different *file* being browsed to, and the sample's own
            // version catches a preset load - which replaces the audio without
            // ever naming a file, so two presets in a row both read as an empty
            // path and a path-only check would leave the previous edit on
            // screen. See Sample::getVersion in the engine.
            //
            // What happens next is not a reset. The edit is carried inside the
            // sample (see vital::Sample::stateToJson), so a new sample means
            // "show the edit that came with it": a preset saved with a trim
            // arrives with the trim, and a file the user just loaded arrives
            // with none - which is the default this used to force, and which is
            // now written down rather than assumed. The one case that would be
            // wrong is a file loaded over a sample that had an edit; that is
            // cleared where the file is loaded (loadSampleFile), because "the
            // handles are about this file" is a fact about the load and not
            // about the difference between two paths.
            {
                auto* sample = proc_.engine().getSample();
                const int version = sample != nullptr ? sample->getVersion() : 0;
                const juce::String path = currentSamplePath();
                if (version != sampleVersion_ || path != pcmPath_)
                {
                    sampleVersion_ = version;
                    pcmPath_ = path;
                    //  Not a file any more: pcm_ is a copy of the selected zone's
                    //  audio, so its owner is (zone, version) and ensurePcm is
                    //  the only place that decides. Dropping it here keeps the
                    //  copy from outliving the sample it was taken from - a
                    //  preset load replaces the audio without naming a file, and
                    //  the drag would otherwise bake the previous preset's clip.
                    invalidatePcm();
                    pullEditFromEngine();
                }

                // The zone table, on the same tick and for a different reason: a
                // table change - a row added, removed, a boundary dragged - moves
                // neither the version nor the path, so it needs its own cheap
                // test to be noticed at all. See Sample::getBankVersion.
                if (sample != nullptr)
                {
                    const int bankVersion = sample->getBankVersion();
                    const int selected = sample->selectedZone();
                    if (bankVersion != zonesBankVersion_ || selected != zonesSelected_)
                    {
                        zones_ = zonesFromEngine (sample);
                        zonesBankVersion_ = bankVersion;
                        zonesSelected_ = selected;
                        refreshBarName();   // the strip counts the zones it is one of
                    }
                }
                // The bar's zones too. WaveView has published its own since the
                // strip was testable; this view never did, and the arrows either
                // side of the name are the only way to load a sample without a
                // file drop - so without this a test has to derive their 15px
                // geometry from the name zone's rectangle, which is a copy of
                // the layout kept outside the file that owns it.
                // (The editor's own rectangles are not published here: they go
                // out at the top of this method, which is also the path a take
                // reaches - see the note there.)
                bar_.publishNameRect();
            }

            auto* sample = proc_.engine().getSample();
            if (sample == nullptr)
                return;

            const int length = sample->originalLength();
            const int rate = sample->sampleRate();
            const juce::String name = juce::String (sample->getName()).trim();
            if (length == shownLength_ && rate == shownRate_ && name == shownName_)
                return;

            shownLength_ = length;
            shownRate_ = rate;
            shownName_ = name;

            peaks_.clear();
            // Sample::buffer() points at the *original-rate* entry of the band-limited
            // table, offset by one sample of leading padding - every entry is a
            // separate allocation of a different size. Reading upsampleLength() from
            // it (the length of the *larger* entry) ran far past the end of that
            // allocation and took the process down; originalLength() is the length
            // that belongs to this pointer, and is what vital's own sample viewer uses.
            const int drawLength = length;
            peaksOf (drawLength > 0 ? sample->buffer() : nullptr, drawLength, peaks_);

            if (name.isEmpty() && length <= 0)
            {
                setCaption ("NO SAMPLE");
                refreshBarName();       // "-", the same strip an empty slot showed before
            }
            else
            {
                refreshBarName();
                refreshCaption();
            }

            // The peaks are new, so a trail describing the old ones means
            // nothing - and its length has to match the new array anyway.
            boost_.clear();
            repaint();
        }

        // One peak per drawn column, so the picture is the same shape whatever
        // the file's length. Pulled out of syncFromEngine when the REC page
        // needed the same envelope for a recorded take: the two sources differ
        // in where the samples come from and in nothing else, and a second copy
        // of this loop is a second answer to "what does the waveform look like".
        static void peaksOf (const float* src, int length, std::vector<float>& out)
        {
            constexpr int kPoints = 320;
            out.clear();
            if (src == nullptr || length <= 0)
                return;

            out.resize ((size_t) kPoints);
            for (int i = 0; i < kPoints; ++i)
            {
                const int from = (int) ((juce::int64) i * length / kPoints);
                const int to = juce::jmax (from + 1,
                                           (int) ((juce::int64) (i + 1) * length / kPoints));
                float peak = 0.0f;
                for (int j = from; j < to && j < length; ++j)
                    peak = juce::jmax (peak, std::abs (src[j]));
                out[(size_t) i] = peak;
            }
        }

        //  The same envelope, for a buffer that is still being written: `length`
        //  columns' worth of axis of which only the first `real` samples exist.
        //  The tail is silence rather than absent, which is the whole point - the
        //  axis is the recorder's limit, so a take a third of the way in has to
        //  leave two thirds of the picture empty instead of drawing its own third
        //  stretched across the whole width.
        //
        //  The loop still costs `real` and not `length`: a column that starts
        //  past the recording is already zero and is not walked to. So a live
        //  envelope costs what has been recorded rather than what has been
        //  allowed, and the first tick of a ten-second take is nearly free.
        static void peaksOfPrefix (const float* src, int real, int length, std::vector<float>& out)
        {
            constexpr int kPoints = 320;
            out.clear();
            if (src == nullptr || length <= 0)
                return;

            out.assign ((size_t) kPoints, 0.0f);
            const int have = juce::jmin (real, length);

            for (int i = 0; i < kPoints; ++i)
            {
                const int from = (int) ((juce::int64) i * length / kPoints);
                if (from >= have)
                    break;

                const int to = juce::jmin (have, juce::jmax (from + 1,
                                           (int) ((juce::int64) (i + 1) * length / kPoints)));
                float peak = 0.0f;
                for (int j = from; j < to; ++j)
                    peak = juce::jmax (peak, std::abs (src[j]));
                out[(size_t) i] = peak;
            }
        }

        // A recorded take's envelope. The loudest channel rather than the first
        // one, because a take is a stereo recording of whatever was on the
        // output and a clip panned right is not a clip that drew silence.
        void buildPeaks (const juce::AudioBuffer<float>& buffer, int)
        {
            peaks_.clear();
            if (buffer.getNumSamples() <= 0)
                return;

            if (buffer.getNumChannels() <= 1)
            {
                peaksOf (buffer.getReadPointer (0), buffer.getNumSamples(), peaks_);
                return;
            }

            std::vector<float> other;
            peaksOf (buffer.getReadPointer (0), buffer.getNumSamples(), peaks_);
            peaksOf (buffer.getReadPointer (1), buffer.getNumSamples(), other);
            for (size_t i = 0; i < peaks_.size() && i < other.size(); ++i)
                peaks_[i] = juce::jmax (peaks_[i], other[i]);
        }

        //  The same rule for a take that is still being written, and the same
        //  reason for the loudest channel rather than the first: a clip panned
        //  right is not a clip that drew silence. The scratch vector is a member
        //  for once, because this runs on every tick of a recording and a
        //  per-tick allocation is the kind of thing that shows up later as "the
        //  editor feels heavy while it records".
        void buildLivePeaks (int channels)
        {
            peaks_.clear();
            if (! live())
                return;

            peaksOfPrefix (liveLeft_, liveSamples_, shownLength_, peaks_);

            if (channels > 1 && liveRight_ != nullptr && liveRight_ != liveLeft_)
            {
                peaksOfPrefix (liveRight_, liveSamples_, shownLength_, liveScratch_);
                for (size_t i = 0; i < peaks_.size() && i < liveScratch_.size(); ++i)
                    peaks_[i] = juce::jmax (peaks_[i], liveScratch_[i]);
            }
        }

        // ---- Save as ---------------------------------------------------------
        //  The third exit, and the one that differs from the other two in *who
        //  names the file*: the drag and TO SAMPLE both write into Generated\
        //  under a name this editor derived, while this one is the user's choice
        //  of both folder and name. The writer is shared (writeBakedFile), so
        //  what leaves by either door is the same audio; only the name differs.
        //
        //  Public because both hosts drive it - the SAMPLE page from the
        //  waveform's right-click menu, the REC page from its own SAVE AS button
        //  - and a second copy of "open a save dialog" on the other page would
        //  be a second opinion about what gets written.
        //
        //  Asynchronous like every save dialog: this returns before the user has
        //  answered, so the outcome arrives through onSavedAs. A host with a
        //  status line sets it (the REC page does); with nobody listening a
        //  refusal goes to an alert, because a save that says nothing is the one
        //  silence a user cannot explain away - while a save that worked is its
        //  own answer (the dialog closed, the file is where they put it).
        std::function<void (const juce::File&, const juce::String&)> onSavedAs;

        void saveEditedSampleAs()
        {
            ensurePcm();

            if (! pcm_.ok())
            {
                reportSaveAs ({}, "there is no audio behind this picture to save");
                return;
            }

            const auto start = sampleedit::saveAsDefaultFile (
                ErraSynthAudioProcessor::generatedAudioDir(), exportStem());

            //  The one trace line before the dialog: it says the press reached
            //  this function and what the dialog will open on. The second half is
            //  the only place the *offered* name is observable on screen - the
            //  writer is measured without a window (tools/zone_drag_test), but
            //  which name a user is shown before touching anything is a fact
            //  about this call, not about the writer.
            if (moddrag::traceEnabled())
                moddrag::trace ("sampleedit saveas open at " + start.getFullPathName());

            chooser_ = std::make_unique<juce::FileChooser> (
                "Save the edited sample as", start, "*.wav");

            //  The callback outlives this call and may outlive the view (a host
            //  can close the editor with the dialog still open), so the view is
            //  reached through a SafePointer - the same shape
            //  PianoRollPage::exportMidiWithDialog uses.
            juce::Component::SafePointer<SampleView> safe (this);

            chooser_->launchAsync (juce::FileBrowserComponent::saveMode
                                    | juce::FileBrowserComponent::canSelectFiles
                                    | juce::FileBrowserComponent::warnAboutOverwriting,
                                   [safe] (const juce::FileChooser& fc)
            {
                if (safe == nullptr)
                    return;

                juce::File out = fc.getResult();
                if (out == juce::File{})
                {
                    //  Dismissed. Written down because "the dialog never opened"
                    //  and "the dialog was cancelled" are the same nothing from
                    //  the outside, and only one of them is a bug.
                    if (moddrag::traceEnabled())
                        moddrag::trace ("sampleedit saveas cancelled");
                    return;
                }

                //  Windows' save dialog hands back a name with no extension when
                //  the user types one; writeWav needs it to produce a .wav.
                if (! out.hasFileExtension ("wav"))
                    out = out.withFileExtension ("wav");

                juce::String whyNot;
                if (! sampleedit::writeBakedFile (safe->pcm_, safe->edit_, out, whyNot))
                {
                    safe->reportSaveAs ({}, whyNot);
                    return;
                }

                safe->reportSaveAs (out, {});
            });
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (peaks_.empty() || r.getWidth() < 4.0f || r.getHeight() < 6.0f)
                return;

            const float totalMs = shownRate_ > 0
                                ? 1000.0f * (float) shownLength_ / (float) shownRate_ : 0.0f;

            // The ruler takes a strip off the bottom of the picture, and only
            // when there is both something to scale and height to spare. The
            // same view sorts into a dock tile a few dozen pixels high, where
            // an axis would eat the waveform it is meant to describe. The
            // rectangle is asked for rather than worked out again here, because
            // the grips are placed against waveArea() and two copies of this
            // rule is how a handle ends up drawn inside the ruler.
            const auto wave = waveArea();
            juce::Rectangle<float> strip;
            if (wave.getBottom() < r.getBottom())
                strip = r.withTop (wave.getBottom());

            const int n = (int) peaks_.size();
            const float midY = wave.getCentreY();
            const float halfH = wave.getHeight() * kAmpBase;
            const int last = juce::jmax (1, n - 1);

            //  The picture is the edit now, not just a recording of it. Two
            //  curves because a level and a fade are two different facts and a
            //  single curve carrying their product would answer "something
            //  changed" to a question nobody asked - a level moves the whole
            //  shape, a fade takes the ends off, and they are told apart here or
            //  not at all. The untouched one is the file's own outline, which the
            //  edit can only ever shrink into; it is drawn first and faint so the
            //  edited curve always reads as the one in front.
            //
            //  Only while the editor is on. The same view is the OSC train's 58px
            //  SMP tab, where this is a readout and a "level" it does not show is
            //  not a level the picture should pretend to have.
            auto peakAt = [&](int i) { return juce::jlimit (0.0f, 1.0f, peaks_[(size_t) i]); };
            const bool shaped = interactive_;
            const float vis = levelVis();
            auto ampAt = [&](int i)
            {
                float a = peaks_[(size_t) i];
                if (shaped)
                    a *= sampleedit::envelopeAt (edit_, (float) i / (float) last) * vis;
                return juce::jlimit (0.0f, 1.0f, a);
            };
            // The waveform and the ruler share this mapping, so a tick and the
            // sample it labels line up by construction rather than by luck.
            auto xAt = [&](int i)
            {
                return wave.getX() + wave.getWidth() * (float) i / (float) juce::jmax (1, n - 1);
            };

            g.setColour (osui::kBody.withAlpha (0.35f));
            g.drawHorizontalLine ((int) midY, wave.getX(), wave.getRight());

            //  One shape, drawn twice: the file's own outline as the ceiling, and
            //  the edit's as the thing being looked at. Both are the same
            //  reflection about the zero line, so the two can only differ by what
            //  the edit did - which is the whole comparison.
            auto shapePath = [&](juce::Path& path, auto&& amp)
            {
                path.startNewSubPath (xAt (0), midY - amp (0) * halfH);
                for (int i = 1; i < n; ++i)
                    path.lineTo (xAt (i), midY - amp (i) * halfH);
                for (int i = n - 1; i >= 0; --i)
                    path.lineTo (xAt (i), midY + amp (i) * halfH);
                path.closeSubPath();
            };

            //  What the file still holds, drawn at full height behind the edited
            //  shape: the part being taken away, in grey, so the colour says
            //  which curve is the sound now. A dashed *outline* was the first
            //  version and it was wrong twice over. The grey line read as a
            //  second waveform rather than as context - and because both shapes
            //  are reflected about the same centre line, the union of an outline
            //  and a smaller shape inside it is just the outline, so the picture
            //  showed the ghost and hid the very change it was there to frame
            //  (measured: a 1.5x boost came out of the pixel probe as 1.9x,
            //  which is the ghost's own height, not the waveform's). A wash
            //  cannot do that: the coloured fill stays the thing being measured.
            if (shaped && ! edit_.isDefault())
            {
                juce::Path ghost;
                shapePath (ghost, peakAt);
                g.setColour (osui::kBodyText.withAlpha (0.20f));
                g.fillPath (ghost);
            }

            juce::Path p;
            shapePath (p, ampAt);

            if (neu::on())
            {
                // A 26% wash is right on a 40px oscillator picture and wrong on a
                // plate this big: over the width of a page it stops describing the
                // waveform and becomes the largest coloured *field* in the window,
                // which is the one thing a skin whose accents are lines and marks
                // cannot have. So it fades towards the baseline, and what the
                // colour then describes is the envelope - which is what it was
                // always there to describe. The reference measures its own
                // envelope the same way: 0.24 at the curve, 0.02 at the baseline.
                //
                // Both ends go through areaAlpha rather than being moved down by
                // hand, so this gradient and every flat plot fill stay in step.
                g.setGradientFill (juce::ColourGradient (accent_.base.withAlpha (neu::areaAlpha (0.26f)),
                                                         0.0f, wave.getY(),
                                                         accent_.base.withAlpha (neu::areaAlpha (0.05f)),
                                                         0.0f, wave.getBottom(), false));
                g.fillPath (p);
            }
            else
            {
                g.setColour (accent_.base.withAlpha (0.30f));
                g.fillPath (p);
            }
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.0f));

            // The played region, as a brightening of the waveform itself rather
            // than a line drawn over it. Vital does the same, and the reason
            // holds here: a line says where the playhead *is*, while the
            // brightening says where it has *been* - which is what someone
            // auditioning a sample is listening for. The waveform has the
            // amplitude to carry it, so the highlight never has to cover the
            // thing being measured, which is what the line used to do.
            if (boost_.size() == peaks_.size())
            {
                for (int i = 0; i < n; ++i)
                {
                    const float amount = boost_[(size_t) i];
                    if (amount <= 0.01f)
                        continue;

                    const float amp = ampAt (i);
                    if (amp <= 0.01f)
                        continue;

                    const float x0 = xAt (i);
                    const float x1 = (i + 1 < n) ? xAt (i + 1) : wave.getRight();
                    const float h = amp * halfH * 2.0f;
                    g.setColour (accent_.base.brighter (0.85f).withAlpha (0.60f * amount));
                    g.fillRect (x0, midY - h * 0.5f, juce::jmax (1.0f, x1 - x0), h);
                }
            }

            if (! strip.isEmpty())
                drawTimeAxis (g, strip, totalMs);

            // Last, so the envelope and the grips sit on top of the played-region
            // trail. The trail is a fact about the last second of playback; the
            // handle the mouse is about to grab has to be in front of it, or the
            // thing being reached for is the thing being covered.
            if (interactive_)
                drawEditor (g, wave);
        }

        // ---- the played-region highlight ------------------------------------
        //  Vital's mechanism, on a CPU: every segment loses a little of itself
        //  each tick, and the segments the playhead crossed since the last tick
        //  are set back to full. What is left is a comet tail that says both
        //  "here" and "where it has been". The two numbers are vital's own -
        //  SampleViewer's kBoostDecay and kSpeedDecayMult - so a sample half a
        //  second long fades at the same rate here as it does there.
        void advanceTrail (float phase)
        {
            if (boost_.size() != peaks_.size())
                boost_.assign (peaks_.size(), 0.0f);

            const bool playing = phase >= 0.0f && ! boost_.empty();
            bool dirty = false;

            if (playing && ! wasPlaying_)
            {
                // A fresh note: the playhead reappears wherever the sample
                // starts, and the stretch between the old position and the new
                // one was never played. Snap to it rather than light it up.
                phase_ = phase;
            }
            wasPlaying_ = playing;

            if (playing)
            {
                const float delta = std::abs (phase - phase_);
                const float decay = juce::jlimit (kBoostDecay, 1.0f,
                                                  1.0f - delta * kSpeedDecayMult);
                for (auto& b : boost_)
                    b *= decay;

                const int n = (int) boost_.size();
                const int from = juce::jlimit (0, n - 1, (int) (phase_ * (float) n));
                const int to   = juce::jlimit (0, n - 1, (int) (phase  * (float) n));

                if (to >= from)
                {
                    for (int i = from; i <= to; ++i)
                        boost_[(size_t) i] = 1.0f;
                }
                else
                {
                    // The loop wrapped under the playhead. The tail belongs to
                    // both ends of the picture, not to the long stretch that
                    // lies between them on screen.
                    for (int i = from; i < n; ++i)
                        boost_[(size_t) i] = 1.0f;
                    for (int i = 0; i <= to; ++i)
                        boost_[(size_t) i] = 1.0f;
                }

                phase_ = phase;
                dirty = true;
            }
            else
            {
                // Nothing sounding. Let the tail die rather than freeze it - a
                // frozen highlight claims the sample is still playing.
                for (auto& b : boost_)
                {
                    if (b <= 0.0f)
                        continue;
                    b = (b * kBoostDecay < kBoostFloor) ? 0.0f : b * kBoostDecay;
                    dirty = true;
                }
            }

            if (dirty)
                repaint();
        }

        // ---- the sample library ---------------------------------------------
        //  The samples on offer, in menu order: the five roots of sampleRoots()
        //  in turn, each walked whole. The fifth is where the synth writes, so a
        //  take you baked a minute ago is in this list instead of only in the
        //  slot that was loaded at the time.  The page does have a library - the same
        //  folders the wavetable strip groups on, plus the synth's own Samples -
        //  and it is read where it lives rather than mirrored into the content
        //  tree, so a sample Xfer ships tomorrow is in the menu then.
        //
        //  Built on demand rather than cached: the walk is ~1150 files over
        //  three small directories, and a list that is one click stale is worse
        //  than a walk that costs a few tens of milliseconds.
        struct SampleHit
        {
            juce::File   file;
            juce::String library;   // "Root" / "Gen" / "Serum1" / "Serum2" / "Vital"
            juce::String rel;       // path inside that root, forward slashes
        };

        static constexpr const char* kSampleWildcard
            = "*.wav;*.aiff;*.aif;*.flac;*.ogg;*.mp3";

        static std::vector<SampleHit> scanSamples()
        {
            std::vector<SampleHit> out;

            for (const auto& root : ErraSynthAudioProcessor::sampleRoots())
            {
                juce::Array<juce::File> found;
                root.dir.findChildFiles (found, juce::File::findFiles, true, kSampleWildcard);

                std::vector<SampleHit> here;
                here.reserve ((size_t) found.size());

                for (const auto& f : found)
                    here.push_back ({ f, root.name,
                                      f.getRelativePathFrom (root.dir).replaceCharacter ('\\', '/') });

                // Sorted inside the root, so the arrows visit one library at a
                // time in the order its folders read, and the roots keep the
                // order sampleRoots() put them in.
                std::sort (here.begin(), here.end(),
                           [] (const SampleHit& a, const SampleHit& b)
                           { return a.rel.compareNatural (b.rel) < 0; });

                out.insert (out.end(), here.begin(), here.end());
            }

            return out;
        }

        juce::String currentSamplePath() const
        {
            auto* sample = proc_.engine().getSample();
            return sample != nullptr ? juce::String (sample->getLastBrowsedFile())
                                     : juce::String();
        }

        void loadSample (const juce::File& file)
        {
            //  Into the zone the page is showing, not always into the first one.
            //  Which zone that is has been a real choice since the strip could
            //  be dragged: with two zones on screen and the second one selected,
            //  a drop that landed on zone 0 put the file somewhere the page was
            //  not looking - so the waveform did not change and the drop read as
            //  having done nothing at all.
            proc_.loadSampleFile (file, file.getFileNameWithoutExtension(), zoneSelected());
        }

        //  The engine's selection, asked for rather than mirrored. The view keeps
        //  zones_ as a snapshot and refreshes it on the same tick syncFromEngine
        //  runs, so reading the engine here is reading the same fact one refresh
        //  earlier - and a mirrored copy is the thing that goes stale between a
        //  click and the tick that follows it.
        int zoneSelected() const
        {
            auto* sample = proc_.engine().getSample();
            return sample != nullptr ? sample->selectedZone() : 0;
        }

        //  The selected row's name as a file stem: trimmed (a row named "  kick "
        //  and a row named "kick" are one name to a user and two strings to a
        //  filesystem), then held against the table's other names - see
        //  sampleedit::uniqueExportStem. Reading the whole column rather than
        //  just the selected row is what lets the two rows of a kit that hold the
        //  same clip export as two files instead of one file twice.
        juce::String exportStemForDrag() const
        {
            auto* sample = proc_.engine().getSample();
            if (sample == nullptr)
                return {};

            juce::StringArray names;
            const int count = sample->zoneCount();
            names.ensureStorageAllocated (count);

            for (int i = 0; i < count; ++i)
                names.add (juce::String (sample->zone (i).name));

            return sampleedit::uniqueExportStem (names, sample->selectedZone());
        }

        //  The row the picture is editing, as one token: "2/5 snare". For the
        //  trace, because two rows of a kit and one clip are the same file path
        //  and two different names.
        juce::String zoneLabelForTrace() const
        {
            auto* sample = proc_.engine().getSample();
            if (sample == nullptr)
                return {};

            const int index = sample->selectedZone();
            return juce::String (index + 1) + "/" + juce::String (sample->zoneCount())
                 + " " + juce::String (sample->zone (index).name).trim();
        }

        void stepSample (int direction)
        {
            const auto hits = scanSamples();
            if (hits.empty())
                return;

            const juce::String current = currentSamplePath();
            int index = -1;
            for (int i = 0; i < (int) hits.size(); ++i)
                if (hits[(size_t) i].file.getFullPathName() == current)
                {
                    index = i;
                    break;
                }

            // No match means the current sample came from none of the four
            // folders - a preset's own sample, or one whose file has since
            // moved. Falling in at the end makes the first press of either
            // arrow land on the library's first or last entry rather than
            // doing nothing.
            if (index < 0)
                index = (direction > 0) ? 0 : (int) hits.size() - 1;
            else
                index = (index + direction + (int) hits.size()) % (int) hits.size();

            loadSample (hits[(size_t) index].file);
        }

        void browseSamples()
        {
            const auto hits = scanSamples();

            juce::PopupMenu top;

            //  Nothing to show is said out loud: an empty menu reads as a click
            //  that missed, and the useful thing to know is which four folders
            //  were looked in.
            if (hits.empty())
            {
                top.addItem (-1, "no samples found", false, false);
                showBarMenu (bar_.namePill(), std::move (top), this, [] (SampleView&, int) {});
                return;
            }

            const juce::String current = currentSamplePath();

            //  One submenu per library, the shape the wavetable strip uses: the
            //  library's own top-level folders are what a reader navigates by,
            //  and 1152 names in one list read as a wall.
            juce::StringArray order;
            std::map<juce::String, juce::PopupMenu> groups;
            juce::String currentGroup;

            for (int i = 0; i < (int) hits.size(); ++i)
            {
                const auto& h = hits[(size_t) i];

                if (! order.contains (h.library))
                    order.add (h.library);

                auto& menu = groups[h.library];
                // Column breaks keep a folder of a hundred one-shots from
                // running off the bottom of the screen - the same shape the
                // wavetable list uses.
                if (menu.getNumItems() > 0 && menu.getNumItems() % kMenuColumnBreak == 0)
                    menu.addColumnBreak();

                const bool isCurrent = h.file.getFullPathName() == current;
                if (isCurrent)
                    currentGroup = h.library;

                // Item ids are the index + 1, which is how they were added
                // above; the grouping is this bar's own contribution.
                menu.addItem (i + 1, h.rel, true, isCurrent);
            }

            for (const auto& name : order)
                top.addSubMenu (name, groups[name], true, nullptr, name == currentGroup);

            showBarMenu (bar_.namePill(), std::move (top), this,
                         [hits] (SampleView& v, int result)
                         {
                             const int index = result - 1;
                             if (index >= 0 && index < (int) hits.size())
                                 v.loadSample (hits[(size_t) index].file);
                         });
        }

    private:
        // The scale under the waveform: round millisecond values, so that the
        // numbers a player reads off the picture are the ones a person says out
        // loud. A 1-2-5 ladder rather than an even division, for that reason.
        static float niceStep (float totalMs, int maxDivs)
        {
            static constexpr float kLadder[] = { 1.0f, 2.0f, 5.0f, 10.0f, 20.0f, 25.0f, 50.0f,
                                                 100.0f, 200.0f, 250.0f, 500.0f, 1000.0f,
                                                 2000.0f, 2500.0f, 5000.0f, 10000.0f,
                                                 20000.0f, 30000.0f, 60000.0f };
            constexpr size_t kCount = sizeof (kLadder) / sizeof (kLadder[0]);
            const float raw = totalMs / (float) juce::jmax (1, maxDivs);
            for (size_t i = 0; i < kCount; ++i)
                if (kLadder[i] >= raw)
                    return kLadder[i];
            return kLadder[kCount - 1];
        }

        // A spine along the waveform's bottom edge, a tick per step, and the
        // numbers only when the spacing leaves room for them. Too narrow for
        // the numbers, the ruler keeps its ticks and drops the text: unlabelled
        // graduations still say "this is time", where overlapping digits say
        // nothing at all.
        void drawTimeAxis (juce::Graphics& g, juce::Rectangle<float> strip, float totalMs) const
        {
            if (totalMs <= 0.0f || strip.getWidth() < 32.0f)
                return;

            const int maxDivs = juce::jlimit (2, 12, (int) (strip.getWidth() / 88.0f));
            const float step = niceStep (totalMs, maxDivs);
            if (step <= 0.0f)
                return;

            const bool labels = step * (strip.getWidth() / totalMs) >= kAxisLabelMinSpacing;

            g.setColour (osui::kBody.withAlpha (0.35f));
            g.drawHorizontalLine ((int) strip.getY(), strip.getX(), strip.getRight());

            constexpr int kMaxTicks = 16;
            float tickX[kMaxTicks];
            int tickCount = 0;
            for (float t = 0.0f; t <= totalMs + 1.0e-3f && tickCount < kMaxTicks; t += step)
                tickX[tickCount++] = strip.getX() + strip.getWidth() * (t / totalMs);

            const float tickBot = strip.getY() + kAxisTickH;
            g.setColour (osui::kBody.withAlpha (labels ? 0.5f : 0.38f));
            for (int i = 0; i < tickCount; ++i)
                g.drawVerticalLine ((int) tickX[i], strip.getY(), tickBot);

            if (! labels)
                return;

            // The unit tag owns the right end, so a number that would land
            // under it is dropped rather than drawn through it.
            constexpr float kUnitW = 16.0f;
            const float labelLimit = strip.getRight() - kUnitW;

            g.setFont (osui::labelFont (8.5f));
            g.setColour (osui::kBodyText.withAlpha (0.75f));
            for (int i = 0; i < tickCount; ++i)
            {
                const juce::String text (juce::roundToInt (step * (float) i));
                auto area = juce::Rectangle<float> (juce::jmax (20.0f, 6.0f * (float) text.length()),
                                                    kAxisLabelH)
                                .withCentre ({ tickX[i], tickBot + kAxisLabelH * 0.5f });
                if (area.getRight() > labelLimit)
                    continue;
                if (area.getX() < strip.getX())
                    area.setX (strip.getX());
                g.drawText (text, area, juce::Justification::centred, false);
            }

            g.setColour (osui::kBodyText.withAlpha (0.5f));
            g.drawText ("ms", strip.withTrimmedLeft (strip.getWidth() - kUnitW),
                        juce::Justification::centredRight, false);
        }

        // ---- the editor ------------------------------------------------------
        //  Eight grips, one mapping. Every rectangle below comes out of
        //  waveArea(), the same rectangle drawPlot fills, so a grip cannot end up
        //  somewhere the sample is not - which is the failure that makes an
        //  editor feel broken rather than merely limited.
        //  The grips are the picture's, and only the picture's. `reset` and
        //  `exportDrag` used to be numbered here as well, because the two
        //  controls they named were drawn over this rectangle; both live in the
        //  name strip now and are ordinary buttons there, so the two names went
        //  with them rather than being left behind as grips nothing can grab.
        enum class Grip { none, trimIn, trimOut, fadeIn, fadeOut, curveIn, curveOut,
                          level };

        float xAt (float u) const
        {
            const auto w = waveArea();
            return w.getX() + w.getWidth() * juce::jlimit (0.0f, 1.0f, u);
        }

        float uAt (float x) const
        {
            const auto w = waveArea();
            return w.getWidth() > 1.0f
                 ? juce::jlimit (0.0f, 1.0f, (x - w.getX()) / w.getWidth()) : 0.0f;
        }

        // ---- the gain axis ---------------------------------------------------
        //  The one mapping everything vertical in this editor reads.
        //
        //  It used to be `jlimit (0, 1, levelGain())`, and that single clamp is
        //  why a boost moved the number and not the picture. levelGain() is
        //  +12 dB at 3.98 and 0 dB at 1.0, so every value above unity folded down
        //  to the same 1.0: the caption climbed to LVL +12.0 dB while the level
        //  line stayed exactly where 0 dB had left it. Below unity it was fine,
        //  which is exactly the half-working gesture that reads as a bug in the
        //  other half.
        //
        //  Unity is the middle now. A line with room above it and below it is the
        //  only arrangement in which "up is louder" can be seen at all, and it is
        //  what the picture needed before the waveform could be scaled by it.
        //  The range is -24 .. +12 dB, which is not symmetric, so the two halves
        //  are mapped separately: each reach of the axis spends itself on its own
        //  extreme, instead of one symmetric mapping that would leave +12 dB
        //  using half the headroom it has.
        float unityY (float db) const
        {
            const auto w = waveArea();
            const float halfH = w.getHeight() * kAmpBase;
            if (db >= 0.0f)
                return w.getCentreY() - halfH * juce::jlimit (0.0f, 1.0f,
                                                              db / sampleedit::kMaxDb);
            return w.getCentreY() + halfH * juce::jlimit (0.0f, 1.0f,
                                                          db / sampleedit::kMinDb);
        }

        //  The inverse, for a drag: the dB the pointer is over. Same two halves,
        //  so the value a drag lands on is the value the line is drawn at. A grab
        //  that left the line somewhere the pointer is not would be the same
        //  disagreement between picture and number this file exists to prevent,
        //  one axis over.
        float dbAtY (float y) const
        {
            const auto w = waveArea();
            const float halfH = juce::jmax (1.0f, w.getHeight() * kAmpBase);
            const float dy = (y - w.getCentreY()) / halfH;
            if (dy <= 0.0f)
                return juce::jlimit (0.0f, sampleedit::kMaxDb, -dy * sampleedit::kMaxDb);
            return juce::jlimit (sampleedit::kMinDb, 0.0f, dy * sampleedit::kMinDb);
        }

        //  How much of its own height a level leaves the waveform: dead silence
        //  at -24 dB, two thirds at unity, full height at +12 dB.
        //
        //  Two thirds rather than a half, even though the axis itself is
        //  symmetric about unity. They answer different questions - the axis is
        //  where 0 dB *is*, and it wants equal room above and below, while this
        //  is how tall the sound is *drawn*, and a picture whose default state
        //  is already half empty reads as broken rather than as reserved. The
        //  straight line through the two extremes passes through 24/36, which is
        //  why this is one expression and not a pair of cases.
        float levelVis() const
        {
            return juce::jlimit (0.0f, 1.0f,
                                 (edit_.levelDb - sampleedit::kMinDb)
                                     / (sampleedit::kMaxDb - sampleedit::kMinDb));
        }

        //  The envelope curve is the waveform's own ceiling, not a line beside
        //  it: the height the picture has at peak 1, scaled by the fade at that
        //  position. It is drawn on the waveform because it *is* the waveform's
        //  shape, and a curve living somewhere else would be a second opinion
        //  about where the sound ends. Note this is NOT unityY(): unityY is
        //  where 0 dB sits on the axis (a reference line, and where the level
        //  grip lives), while this is how tall the sound is - the two answer
        //  different questions and were the same function only by accident.
        float envelopeY (float gain) const
        {
            const auto w = waveArea();
            return w.getCentreY() - gain * levelVis() * w.getHeight() * kAmpBase;
        }
        float plateauY() const { return envelopeY (1.0f); }

        // A zero-length fade would park its grip exactly on the trim line, where
        // one press would have to mean two things. The grip is offset until there
        // is room for both. Only the grip: the envelope is not, so the picture
        // never claims a fade that is not there.
        juce::Point<float> fadeCentre (bool isIn) const
        {
            const float line = isIn ? xAt (edit_.in) : xAt (edit_.out);
            const float at = xAt (isIn ? edit_.in + edit_.fadeIn : edit_.out - edit_.fadeOut);
            return { isIn ? juce::jmax (at, line + kParkOffset)
                          : juce::jmin (at, line - kParkOffset), plateauY() };
        }

        //  The shape's own handle: a dot on the fade's curve, halfway along it. It
        //  is placed through the same envelopeY the curve is drawn with, so it is
        //  on the curve by construction rather than by a second piece of
        //  arithmetic that could drift from the first. Dragging it up is a rise
        //  that comes up sooner - a higher curve - which puts the dot higher too:
        //  the handle follows the pointer rather than fighting it.
        juce::Point<float> curveGripCentre (bool isIn) const
        {
            const float u = isIn ? edit_.in + edit_.fadeIn * 0.5f
                                 : edit_.out - edit_.fadeOut * 0.5f;
            const float g = sampleedit::curveShape (isIn ? edit_.curveIn : edit_.curveOut, 0.5f);
            return { xAt (u), envelopeY (g) };
        }

        //  A fade too short to hold two dots would have this one and the length's
        //  own dot fighting over the same press, and the loser would look like a
        //  gesture that did nothing. Below the gap there is no shape handle: the
        //  curve is still settable from the menu, and the dot appears as soon as
        //  the fade is long enough to have a middle.
        bool curveGripShown (bool isIn) const
        {
            const float edge = xAt (isIn ? edit_.in : edit_.out);
            const float tip  = xAt (isIn ? edit_.in + edit_.fadeIn : edit_.out - edit_.fadeOut);
            return std::abs (tip - edge) >= kCurveGripGap;
        }

        juce::Point<float> levelCentre() const
        {
            const auto w = waveArea();
            //  On unity's line, which is the one it drags - not on the envelope
            //  ceiling, which moves with the *waveform* and would take the grip
            //  with it for a reason unrelated to the level.
            return { xAt (0.5f * (edit_.in + edit_.out)),
                     juce::jlimit (w.getY() + kHandleR + 2.0f,
                                   w.getBottom() - kHandleR - 2.0f,
                                   unityY (edit_.levelDb)) };
        }

        //  There is no resetRect / exportRect here any more, and their absence is
        //  the point. Both controls belong to the name strip above this picture
        //  now (WavetableBar::setEditActions) - which is why the waveform is
        //  24px taller than it was, and why a press on a fade grip can no longer
        //  start a file drag. Their rectangles still reach the trace through
        //  publishEditRects(), under the same `reset` and `crosshair` names.
        //
        //  An export needs audio behind the selected row. It used to ask whether
        //  a *file* was behind it - "the engine remembers the one it loaded,
        //  which is the whole of the answer" - and with one sample that was the
        //  same question. With a table of zones it is not: the path is one
        //  string for the whole instrument, so only the row it pointed at could
        //  be dragged out, and a row that arrived from a preset (no path at all)
        //  could not be dragged even though it plays perfectly well.
        //
        //  Asked of the selected zone's own length, then - the same fact the
        //  zone map colours its rows by (zonesFromEngine). A row that addZone
        //  gave the shared silent buffer has a length of nothing, so an empty row
        //  is still refused, which is the one part of the old answer worth
        //  keeping.
        bool canExport() const
        {
            // A take has no file behind it, which is exactly why it has to be
            // exportable: the recorded buffer in memory is the whole of it.
            if (takeMode_)
                return pcm_.ok();

            auto* sample = proc_.engine().getSample();
            return sample != nullptr && sample->zoneSampleLength (sample->selectedZone()) > 0;
        }

        // Hit testing, in the order the eye reads: the round grips, then the
        // lines. The round grips have to beat the trim bands even though they are
        // checked later in the drawing, because a fade dragged to zero sits
        // beside its own trim line and "the dot I can see" must win over "the
        // line I can also see".
        //
        //  The two boxes that used to come first - the reset glyph and the
        //  export crosshair - are not in this picture any more, so there is
        //  nothing here to answer before the grips do.
        Grip gripAt (juce::Point<float> p) const
        {
            const auto w = waveArea();
            // The trim bands reach outside the picture by their own width. A full
            // trim puts its line exactly ON the edge, and `Rectangle::contains`
            // excludes the right and bottom edges - so the band a user is meant to
            // grab sat half outside the rectangle the hit test accepted, which
            // measured as "the trim-out line does not move when dragged".
            if (! w.expanded (kTrimBand, 0.0f).contains (p))
                return Grip::none;

            if (p.getDistanceFrom (fadeCentre (true))  <= kGripR) return Grip::fadeIn;
            if (p.getDistanceFrom (fadeCentre (false)) <= kGripR) return Grip::fadeOut;
            //  Taken before the level's, because the two can land on one spot:
            //  that dot rides the trim's midpoint and this one the fade's, and
            //  those are the same x whenever the fade fills the whole trim. The
            //  shape is the more specific of the pair - it has a window of its
            //  own, and the menu is the other way to set it - so it answers first.
            if (curveGripShown (true)
                && p.getDistanceFrom (curveGripCentre (true))  <= kGripR) return Grip::curveIn;
            if (curveGripShown (false)
                && p.getDistanceFrom (curveGripCentre (false)) <= kGripR) return Grip::curveOut;
            if (w.contains (p) && p.getDistanceFrom (levelCentre()) <= kGripR) return Grip::level;

            if (std::abs (p.x - xAt (edit_.in))  <= kTrimBand) return Grip::trimIn;
            if (std::abs (p.x - xAt (edit_.out)) <= kTrimBand) return Grip::trimOut;
            return Grip::none;
        }

        // The same name the trace prints, so a probe and the app are talking about
        // one set of grips rather than two. A press that lands on the wrong one is
        // invisible in the result - the edit simply does not change - so the name
        // is written down at the moment of the press.
        static const char* gripName (Grip g)
        {
            switch (g)
            {
                case Grip::trimIn:     return "trimIn";
                case Grip::trimOut:    return "trimOut";
                case Grip::fadeIn:     return "fadeIn";
                case Grip::fadeOut:    return "fadeOut";
                case Grip::curveIn:    return "curveIn";
                case Grip::curveOut:   return "curveOut";
                case Grip::level:      return "level";
                default:               return "none";
            }
        }

        static juce::MouseCursor cursorFor (Grip g)
        {
            switch (g)
            {
                case Grip::trimIn:
                case Grip::trimOut:
                case Grip::fadeIn:
                case Grip::fadeOut:    return juce::MouseCursor::LeftRightResizeCursor;
                //  The shape handle moves in y, so it advertises the same axis the
                //  level does - one up-down cursor for the two things in the
                //  picture that are dragged up and down.
                case Grip::curveIn:
                case Grip::curveOut:   return juce::MouseCursor::UpDownResizeCursor;
                case Grip::level:      return juce::MouseCursor::UpDownResizeCursor;
                default:               return juce::MouseCursor::NormalCursor;
            }
        }

        juce::String tooltipFor (Grip g) const
        {
            switch (g)
            {
                case Grip::trimIn:     return "Trim in - drag, hold Alt for a free edge";
                case Grip::trimOut:    return "Trim out - drag, hold Alt for a free edge";
                case Grip::fadeIn:     return "Fade in - drag the length, right click for the curve";
                case Grip::fadeOut:    return "Fade out - drag the length, right click for the curve";
                case Grip::curveIn:    return "Fade in shape - drag up or down";
                case Grip::curveOut:   return "Fade out shape - drag up or down";
                case Grip::level:      return "Level - drag up or down, double click for 0 dB";
                default: return "The noise layer's sample, loaded from outside the preset";
            }
        }

        // ---- what the edit does to the caption -------------------------------
        //  Three cases, and only the first two say anything just by existing:
        //
        //   a take still being recorded   progress against the limit the axis is
        //                                 drawn to. The clip form below would
        //                                 report that limit as the take's length
        //                                 from its very first frame.
        //   a picture with no bar above   the OSC train's 58px SMP tab, where the
        //                                 line is the only place the sample is
        //                                 spelled out - name, count, rate, length.
        //   the SAMPLE page               the bar above already says the name and
        //                                 the axis below already says the length.
        //                                 What is left is what the *edit* did, and
        //                                 until there is an edit the line is empty.
        //
        //  The third case used to print the name again in grey underneath the
        //  plate that already had it, then a sample count and a rate - three
        //  numbers that describe the file rather than the picture, in the one
        //  place on the page the eye lands first. Restating what is already on
        //  screen is not a caption, it is a second title.
        void refreshCaption()
        {
            //  Before the first sync there is nothing to describe: a -1 length and
            //  no name is "not looked at yet", not "empty". Saying NO SAMPLE here
            //  would put the empty state on screen for the frame between a page
            //  getting its size and its first tick.
            if (shownLength_ < 0 && shownName_.isEmpty() && ! live())
                return;

            juce::String text;

            if (live())
            {
                //  A recording in progress is the one caption about the
                //  *recorder* rather than about a clip: the first number is where
                //  it has got to and the second is the limit the axis is drawn
                //  to. The clip form below would report that limit as the take's
                //  length from its first frame - "10000 ms" for a take a tenth of
                //  a second old.
                const double rate = juce::jmax (1.0, (double) shownRate_);
                text = takeName_ + "   RECORDING   "
                     + juce::String ((double) liveSamples_ / rate, 2)
                     + " / " + juce::String ((double) shownLength_ / rate, 1) + " s";
            }
            else if (shownLength_ <= 0 && shownName_.isEmpty())
            {
                text = "NO SAMPLE";
            }
            else if (barShown_)
            {
                //  Empty is a state this row is allowed to be in - it is what the
                //  SAMPLE page looks like until something is changed. resized()
                //  keeps the row's height either way, so the waveform does not
                //  jump on the first pixel of a trim drag.
                text = editNote();
            }
            else
            {
                const juce::String shown (shownName_.isEmpty() ? juce::String ("SAMPLE")
                                                               : shownName_);
                const juce::String ms (shownRate_ > 0 ? 1000.0 * shownLength_ / shownRate_ : 0.0, 0);
                text = shown + "   " + juce::String (shownLength_) + " @ "
                     + juce::String (shownRate_ / 1000.0, 1) + "k   " + ms + " ms";

                const juce::String note = editNote();
                if (note.isNotEmpty())
                    text << "   " << note;
            }

            //  Written on every refresh rather than only when it changes: "the
            //  row under the bar is empty on the SAMPLE page" is the whole of
            //  what this change claims, and a claim about absence needs
            //  something in the record that could have said otherwise. The size
            //  is in the line because three views share this code - the sample
            //  page, the REC page's clip and the 58px SMP tab - and a probe
            //  reading the last line was reading whichever of them happened to
            //  answer last.
            if (moddrag::traceEnabled())
                moddrag::trace ("samplecaption " + juce::String (getWidth()) + "x"
                                + juce::String (getHeight())
                                + " bar=" + juce::String (barShown_ ? 1 : 0)
                                + " live=" + juce::String (live() ? 1 : 0)
                                + " \"" + text + "\"");

            setCaption (text);
        }

        //  What the edit did, as one run of text - the length it now plays, its
        //  level, and the two fade shapes - or nothing while it is untouched.
        //  One function rather than two copies because two of the three caption
        //  forms above want the same words at different indents, and these are
        //  the only words that had to survive the deletion of the line around
        //  them.
        //
        //  The shape is written only while there is one: the handle draws the
        //  shape, not the parameter, so a curve dragged somewhere flat enough to
        //  look like the old straight line still says which way it was dragged.
        //  Written through the menu's own namer, so the two readouts of one
        //  number cannot end up disagreeing.
        juce::String editNote() const
        {
            if (edit_.isDefault())
                return {};

            const double keptMs = shownRate_ > 0
                ? 1000.0 * (double) shownLength_ * (double) edit_.kept() / shownRate_ : 0.0;

            juce::String text = "-> " + juce::String (keptMs, 0) + " ms";

            if (std::abs (edit_.levelDb) > 0.05f)
                text << "   LVL " << juce::String (edit_.levelDb, 1) << " dB";

            if (std::abs (edit_.curveIn) > 0.02f || edit_.curveIn >= sampleedit::kCurveS)
                text << "   FI " << sampleedit::curveName (edit_.curveIn);
            if (std::abs (edit_.curveOut) > 0.02f || edit_.curveOut >= sampleedit::kCurveS)
                text << "   FO " << sampleedit::curveName (edit_.curveOut);

            return text;
        }

        //  Whether each of the strip's two editor controls has anything to do.
        //  Read on every sync and on every edit change, because the two facts
        //  move independently of the name: dragging a trim makes the reset glyph
        //  appear, and loading a sample from the list makes the crosshair live,
        //  and neither of those changes what the strip is called.
        void refreshBarActions()
        {
            bar_.setEditActions (! edit_.isDefault(), canExport());
        }

        // The strip's label. The zone suffix appears only when there is more
        // than one zone, which is what keeps a one-zone picture - the default,
        // and every preset saved before zones - labelled exactly as it was.
        //
        //  The strip's other two controls are read here as well, above the
        //  branches below and not inside one of them: what the strip is called
        //  and whether its crosshair has a file behind it are different
        //  questions, and the early returns are the exact cases - a take, an
        //  empty slot - where the answer to the second one is least like the
        //  answer to the first.
        void refreshBarName()
        {
            refreshBarActions();

            if (takeMode_)
            {
                bar_.setName (takeName_.isEmpty() ? juce::String ("TAKE") : takeName_);
                bar_.setZoneSlot (juce::String(), false);   // a take has no zone table
                return;
            }

            if (shownName_.isEmpty() && shownLength_ <= 0)
            {
                bar_.setName ("-");
                bar_.setZoneSlot (juce::String(), false);
                return;
            }

            //  The counter is the pill's now, not the name's. It used to be
            //  appended to the name here, which made the whole strip one button -
            //  pressing "[2/3]" opened the sample list, because with one strip
            //  there was nothing else it could be. They are two questions with
            //  two answers: the name picks the clip, the pill beside it picks
            //  which zone of that clip.
            bar_.setName (shownName_.isEmpty() ? juce::String ("SAMPLE") : shownName_);

            const int n = zones_.count();
            const bool many = n > 1;

            bar_.setZoneSlot (many ? "[" + juce::String (zones_.selected + 1) + "/"
                                         + juce::String (n) + "]"
                                   : juce::String(),
                              many);

            //  A picker left open across a zone removal would be a list offering
            //  a row that no longer exists. Closing it is cheaper than renumbering
            //  it under the pointer - and the count collapsing to one is exactly
            //  the case where the pill it was anchored to has just been hidden.
            if (picker_.isOpen() && (! many || bar_.zoneSlotBounds().isEmpty()))
                picker_.close();
        }

        // Which zone is selected decides which edit Sample::getEdit returns, so
        // the two have to move together. Reached from the "a new sample" branch
        // of syncFromEngine and from selectZone - the latter changes neither the
        // version nor the path, because moving the selection is not loading a
        // sample and the branch above would never fire for it.
        void pullEditFromEngine()
        {
            const auto fromEngine = editFromEngine (proc_.engine().getSample());
            if (sampleedit::describe (fromEngine) == sampleedit::describe (edit_))
                return;

            edit_ = fromEngine;
            // A different edit means a different zone, and pcm_ is a copy of the
            // selected one - so it describes audio this edit is no longer about.
            // (The zone index is compared by ensurePcm; this is the case where the
            // index did not move but the row it points at did.)
            invalidatePcm();
            refreshCaption();
        }

        void editChanged()
        {
            // The edit is part of the preset, so every gesture writes it back
            // into the sample it describes - that is what makes SAVE capture a
            // trim. A take is not the engine's sample, so there it stays here:
            // the REC page owns that one and reads it back through edit().
            if (! takeMode_)
                editToEngine (proc_.engine().getSample(), edit_);

            refreshCaption();
            //  The strip's reset glyph is armed by "the edit is not the default",
            //  so it has to be re-read at the one moment that answer changes -
            //  here, where every gesture that touches the edit arrives.
            refreshBarActions();
            publishEditRects (true);
            repaint();
        }

        void resetEdit()
        {
            edit_.reset();
            editChanged();
        }

        // The decode happens here rather than on every tick: snapping and the bake
        // both need the file, and neither is needed until the user touches
        // something. Stepping through a folder with the arrows therefore costs
        // nothing, which is the case a decode-per-sample-change would ruin.
        //  Decoded on the first gesture, not before - and decoded from the
        //  *selected zone* rather than from a file.
        //
        //  It used to read `currentSamplePath()`, i.e. Sample::last_browsed_file_,
        //  which is one string for the whole instrument (sample_source.h:398).
        //  With one sample that was the same thing as "the sample". With a table
        //  of zones it is not: switching rows moved the picture (the engine's
        //  current_data_ follows the selection) but not the decoded audio, so the
        //  drag carried whichever clip was browsed to last, whichever row was on
        //  screen. A row that came from a preset had no path at all.
        //
        //  Two numbers decide whether the copy is still the right one: which row
        //  is selected, and the sample's own version. Zone selection is in
        //  neither version on purpose (Sample::selectZone does not republish - the
        //  audio thread never reads it), so it has to be compared separately; and
        //  an edit bumps neither, which is what keeps a dragged trim handle from
        //  re-copying megabytes of audio per pixel.
        void ensurePcm()
        {
            if (takeMode_)
                return;               // the take is already in pcm_; there is no file

            auto* sample = proc_.engine().getSample();
            if (sample == nullptr)
                return;

            const int zone = sample->selectedZone();
            const int version = sample->getVersion();
            if (zone == pcmZone_ && version == pcmVersion_)
                return;

            pcmZone_ = zone;
            pcmVersion_ = version;

            // A row addZone created holds the shared silent buffer: a real
            // pointer at a length of nothing. That is "no audio", not "quiet
            // audio", and baking it would write a file of four zeros.
            if (sample->zoneSampleLength (zone) <= 0)
            {
                pcm_ = sampleedit::Pcm();
            }
            else
            {
                pcm_ = sampleedit::fromSamples (sample->selectedSamples (false),
                                                sample->selectedSamples (true),
                                                sample->originalLength(),
                                                (double) sample->sampleRate());
            }

            if (moddrag::traceEnabled())
                moddrag::trace ("sampleedit pcm zone=" + juce::String (zone + 1)
                                + " samples=" + juce::String (pcm_.length())
                                + " rate=" + juce::String (sample->sampleRate()));
        }

        //  Drop the decoded audio. The owner is (zone, version), so "forget it"
        //  is two numbers rather than a cleared buffer that a later call could
        //  mistake for "we already decoded this one" - which is what the old
        //  path comparison did whenever both paths were empty.
        void invalidatePcm()
        {
            pcm_ = sampleedit::Pcm();
            pcmZone_ = -1;
            pcmVersion_ = -1;
        }

        void setTrim (bool isIn, juce::Point<float> p, bool freeEdge)
        {
            const int n = juce::jmax (1, pcm_.ok() ? pcm_.length() : shownLength_);
            float u = uAt (p.x);
            if (! freeEdge && pcm_.ok())
            {
                int index = (int) std::lround (u * (float) n);
                index = sampleedit::snapToZeroCrossing (pcm_, index, kSnapWindow);
                u = (float) index / (float) n;
            }

            // The two edges may not cross, and may not meet: a trim of no samples
            // is a trim of no sound, and the exported file would be empty with
            // nothing on screen to say why.
            const float gap = juce::jmax ((float) kMinTrimSamples / (float) n, 1.0e-5f);
            if (isIn) edit_.in  = juce::jlimit (0.0f, juce::jmax (0.0f, edit_.out - gap), u);
            else      edit_.out = juce::jlimit (juce::jmin (1.0f, edit_.in + gap), 1.0f, u);

            const float span = juce::jmax (1.0e-5f, edit_.out - edit_.in);
            edit_.fadeIn  = juce::jmin (edit_.fadeIn,  span * 0.999f);
            edit_.fadeOut = juce::jmin (edit_.fadeOut, span * 0.999f);
            editChanged();
        }

        void setFade (bool isIn, juce::Point<float> p)
        {
            const float span = juce::jmax (1.0e-5f, edit_.out - edit_.in);
            const float t = uAt (p.x);
            float length = isIn ? (t - edit_.in) : (edit_.out - t);
            length = juce::jlimit (0.0f, span * 0.999f, length);
            if (length < span * 0.004f)
                length = 0.0f;     // a fade nobody can see is a fade nobody wants
            if (isIn) edit_.fadeIn = length; else edit_.fadeOut = length;
            editChanged();
        }

        void setLevel (juce::Point<float> p)
        {
            //  Relative, so grabbing the line anywhere does not jump it to the
            //  pointer - but measured *through the axis*, so the line keeps the
            //  pointer where the pointer took it. The old version stepped by a
            //  fixed dB-per-pixel while the line was drawn through a clamp, so
            //  the two disagreed by exactly the amount the clamp threw away.
            edit_.levelDb = juce::jlimit (sampleedit::kMinDb, sampleedit::kMaxDb,
                                          startDb_ + dbAtY (p.y) - dbAtY (pressAt_.y));
            editChanged();
        }

        //  The shape, dragged. Relative like the level, and for the same reason:
        //  the curve is redrawn under the handle as the number changes, so a
        //  mapping from a pixel to the parameter would leave the handle chasing a
        //  target that moves with it. The sign is what makes the gesture and the
        //  shape agree - up is a rise that comes up sooner, a sooner rise is drawn
        //  higher in the picture, and a higher curve is a handle that has itself
        //  travelled up.
        void setCurve (bool isIn, juce::Point<float> p)
        {
            //  A drag that starts on the reserved S comes in from the fast end:
            //  the S is a shape rather than a place on this scale, so there is no
            //  nearer point along the scale to slide to from it.
            const float from = (startCurve_ >= sampleedit::kCurveS)
                                   ? sampleedit::kCurveDragMax : startCurve_;

            const float k = juce::jlimit (sampleedit::kCurveMin, sampleedit::kCurveDragMax,
                                          from + (pressAt_.y - p.y) * kCurveSens);
            if (isIn) edit_.curveIn = k; else edit_.curveOut = k;
            editChanged();
        }

        void showCurveMenu (bool isIn)
        {
            juce::PopupMenu menu;
            const float current = isIn ? edit_.curveIn : edit_.curveOut;

            auto isAt = [current] (float k) { return std::abs (current - k) < 0.02f; };

            //  The three shapes the menu has always offered, each entry setting the
            //  value that reproduces it exactly. A curve dragged somewhere between
            //  them gets a line of its own rather than a tick on the nearest one:
            //  this menu is also the only readout of what the handle settled on.
            if (! isAt (0.0f) && ! isAt (sampleedit::kCurveMin) && current < sampleedit::kCurveS)
                menu.addItem (10, "Current: " + sampleedit::curveName (current), false, true);

            menu.addItem (1, sampleedit::curveName (0.0f), true, isAt (0.0f));
            menu.addItem (2, sampleedit::curveName (sampleedit::kCurveMin),
                          true, isAt (sampleedit::kCurveMin));
            menu.addItem (3, sampleedit::curveName (sampleedit::kCurveS),
                          true, current >= sampleedit::kCurveS);

            // Anchored on the grip rather than on the mouse: the menu belongs to
            // the fade, and a click that moved a pixel should not move the menu
            // with it. The rectangle is what keeps that; showAt would collapse
            // it to the point.
            const auto origin = getScreenBounds().getPosition();
            const auto c = fadeCentre (isIn);
            osui::menu::showWith (menu, *this,
                                  juce::PopupMenu::Options().withTargetScreenArea (
                                      juce::Rectangle<int> (origin.getX() + (int) c.x - 24,
                                                            origin.getY() + (int) c.y - 8, 48, 16)),
                                  [this, isIn] (int result)
                                {
                                    if (result <= 0)
                                        return;
                                    const float k = (result == 2) ? sampleedit::kCurveMin
                                                  : (result == 3) ? sampleedit::kCurveS
                                                                  : 0.0f;
                                    if (isIn) edit_.curveIn = k;
                                    else      edit_.curveOut = k;
                                    editChanged();
                                });
        }

        //  The stem both exits file under - the drag, and the name a Save as
        //  offers first. One function rather than two copies, because "what this
        //  clip is called" is now asked by two buttons and a second answer would
        //  be a second opinion.
        //
        //  Named after the row it came from, with any `_edit` this editor put
        //  there itself taken off. Naming it after the *sample* instead gave the
        //  second drag of the same sound `..._edit_edit.wav`: the first export is
        //  a legitimate thing to drop back on the synth and become the loaded
        //  sample, and from then on the name had grown a suffix per round trip.
        //
        //  The row's own name rather than the file behind the sample: that file
        //  is one for the whole instrument, so the second row of a kit exported
        //  under the first row's name - and a row that arrived from a preset had
        //  no file to borrow a name from at all. Every way a row can arrive
        //  (addZone, a drop, a preset load) names the row itself
        //  (Sample::setZoneName), and it is the same word the zone map shows.
        //
        //  Two rows can carry the same name (one clip dropped on two rows is how
        //  a kit gets two trims of it), so the stem is read from the whole table -
        //  exportStemForDrag - rather than from the selected row alone.
        juce::String exportStem() const
        {
            juce::String stem = takeMode_ ? sampleedit::stripEditSuffix (takeName_)
                                          : exportStemForDrag();
            //  The shown name is the last resort (a preset row with an empty
            //  table entry), and it gets the same strip: a sample loaded from a
            //  previous export is called `foo_edit` here, and the file it leaves
            //  as must not be `foo_edit_edit.wav`.
            if (stem.isEmpty())
                stem = sampleedit::stripEditSuffix (shownName_);
            if (stem.isEmpty())
                stem = "sample";
            return stem;
        }

        void startExportDrag()
        {
            ensurePcm();

            juce::String whyNot;
            const juce::File out = sampleedit::bakeToFile (
                pcm_, edit_, ErraSynthAudioProcessor::generatedAudioDir(), exportStem(), whyNot);

            if (! out.existsAsFile())
            {
                // A drag that carried the wrong edit and a drag that carried none
                // are the same file name, so the numbers the gesture produced are
                // written down next to the file it produced - or next to the
                // reason there is no file.
                moddrag::trace ("sampleedit drag refused " + whyNot
                                + " " + sampleedit::describe (edit_));
                return;
            }

            moddrag::trace ("sampleedit drag " + out.getFullPathName()
                            + " bytes=" + juce::String (out.getSize())
                            + " " + sampleedit::describe (edit_));

            // The native drag, owned by the OS from here on: it takes the file
            // and the mouse, and JUCE hands the job to a worker thread, so this
            // returns immediately and never sees the mouse up.
            juce::DragAndDropContainer::performExternalDragDropOfFiles (
                { out.getFullPathName() }, false, this);
        }

        // ---- the save-as report ----------------------------------------------
        //  The dialog and the writer are public - see saveEditedSampleAs, up
        //  with the exits it belongs to. What stays here is where the answer
        //  goes, which no host needs to know about.
        void reportSaveAs (const juce::File& file, const juce::String& whyNot)
        {
            if (moddrag::traceEnabled())
                moddrag::trace (file.existsAsFile()
                                    ? "sampleedit saveas " + file.getFullPathName()
                                          + " bytes=" + juce::String (file.getSize())
                                          + " " + sampleedit::describe (edit_)
                                    : "sampleedit saveas refused " + whyNot
                                          + " " + sampleedit::describe (edit_));

            if (onSavedAs != nullptr)
            {
                onSavedAs (file, whyNot);
                return;
            }

            if (file.existsAsFile())
                return;

            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                    "Could not save the sample", whyNot);
        }

        void showWaveMenu (juce::Point<int> screenAt)
        {
            juce::PopupMenu menu;
            menu.addItem (1, "Save as...");

            juce::Component::SafePointer<SampleView> safe (this);
            osui::menu::showAt (menu, *this, screenAt,
                                [safe] (int result)
                                {
                                    if (safe == nullptr || result <= 0)
                                        return;
                                    if (result == 1)
                                        safe->saveEditedSampleAs();
                                });
        }

        // ---- publishing the grips --------------------------------------------
        //  Same mechanism as WavetableBar::publishNameRect: the rectangles go into
        //  the drag trace so a test can press where the app says the grip is.
        //  Recomputing them in Python is how the two versions of the geometry
        //  drift apart, and a test that presses the wrong pixel is a test that
        //  reports "the gesture does nothing" about a gesture nobody made.
        //
        //  `force` is for the moment a gesture lands: throttled publishing would
        //  otherwise hand the test the rectangles from before the drag.
        void publishEditRects (bool force = false) const
        {
            if (! interactive_ || ! moddrag::traceEnabled() || ! isShowing())
                return;

            const auto now = juce::Time::getMillisecondCounter();
            if (! force && now - lastPublish_ < 250)
                return;
            lastPublish_ = now;

            const auto origin = getScreenBounds().getPosition();
            auto line = [&origin] (const char* what, juce::Rectangle<float> r)
            {
                return juce::String ("fxedit ") + what + " screen "
                     + juce::String (origin.getX() + (int) std::lround (r.getX())) + " "
                     + juce::String (origin.getY() + (int) std::lround (r.getY())) + " "
                     + juce::String ((int) std::lround (r.getWidth())) + " "
                     + juce::String ((int) std::lround (r.getHeight()));
            };

            const auto w = waveArea();
            moddrag::trace (line ("rect", w));

            //  The editor's two controls have moved up into the name strip, so
            //  their rectangles now come from there - and arrive in screen
            //  coordinates already, which is what every one of these lines
            //  carries. They keep the names they had on the picture: a probe
            //  looking for the crosshair is asking where the export is, not
            //  which component happens to draw it.
            if (const auto r = bar_.resetScreenBounds(); ! r.isEmpty())
                moddrag::trace ("fxedit reset screen " + r.toString());
            if (const auto r = bar_.exportScreenBounds(); ! r.isEmpty())
                moddrag::trace ("fxedit crosshair screen " + r.toString());

            // The trim bands are published as their lower part only. The fade
            // grips live on the ceiling, and a test that pressed the middle of the
            // band would be testing whichever of the two the hit test happens to
            // prefer rather than the line it meant.
            const juce::Rectangle<float> band (0.0f, w.getY() + w.getHeight() * 0.55f,
                                               kTrimBand * 2.0f, w.getHeight() * 0.45f);
            moddrag::trace (line ("trimin",  band.withCentre ({ xAt (edit_.in),  band.getCentreY() })));
            moddrag::trace (line ("trimout", band.withCentre ({ xAt (edit_.out), band.getCentreY() })));
            auto dot = [&] (const char* what, juce::Point<float> c)
            {
                moddrag::trace (line (what, juce::Rectangle<float> (0.0f, 0.0f,
                                                                    kGripR * 2.0f, kGripR * 2.0f)
                                                 .withCentre (c)));
            };
            dot ("fadein",  fadeCentre (true));
            dot ("fadeout", fadeCentre (false));
            //  Published whether or not it is drawn: the shape dot is hidden on a
            //  fade too short to hold it, and a probe that pressed the rectangle
            //  anyway would be testing a press the interface never offers. The
            //  state line below carries the curve values too, so a probe has both
            //  the geometry and the number the gesture is supposed to move.
            dot ("curvein",  curveGripCentre (true));
            dot ("curveout", curveGripCentre (false));
            dot ("level",   levelCentre());
            moddrag::trace ("fxedit state " + sampleedit::describe (edit_));
            // What the picture is editing. In take mode there is no file behind
            // it - the REC page's clip is named and not yet written anywhere - so
            // reporting the engine's *sample* path there would tell a test about
            // a different sound than the one on screen, which is the one thing
            // this line exists not to do.
            //
            // A table has the same problem for a different reason: the path is
            // one for the whole instrument, so it names a clip that may well not
            // be the row on screen. The row is what the picture edits (ensurePcm
            // copies it), so the row - index, count and name - is what is
            // reported. A probe reading a path here would have concluded that
            // two rows are one clip, which is the bug this whole change is about.
            moddrag::trace ("fxedit file "
                            + (takeMode_ ? takeName_ : zoneLabelForTrace()));
        }

        // ---- drawing the editor ---------------------------------------------
        void drawEditor (juce::Graphics& g, juce::Rectangle<float> w)
        {
            const float xin = xAt (edit_.in), xout = xAt (edit_.out);
            const float left = juce::jmin (xin, xout), right = juce::jmax (xin, xout);

            // What the trim leaves out is washed over rather than covered up. The
            // reason to trim is almost always something visible in the part being
            // cut, and hiding it would take away the thing being looked at.
            g.setColour (osui::kTextBg.withAlpha (0.66f));
            if (left > w.getX())
                g.fillRect (juce::Rectangle<float> (w.getX(), w.getY(), left - w.getX(), w.getHeight()));
            if (right < w.getRight())
                g.fillRect (juce::Rectangle<float> (right, w.getY(), w.getRight() - right, w.getHeight()));

            // The envelope, from the same function the bake uses. It is drawn on
            // the waveform rather than over a gap in it, so there is no filled
            // band between the two any more: the waveform is scaled by this
            // envelope itself now, and shading the space between a curve and its
            // own shape would be drawing a distance of zero. What says "this much
            // was taken off" is the grey outline of the untouched file sitting
            // behind the coloured one.
            const int steps = juce::jlimit (24, 240, (int) w.getWidth());
            juce::Path top;
            bool started = false;
            for (int i = 0; i <= steps; ++i)
            {
                const float u = edit_.in + (edit_.out - edit_.in) * (float) i / (float) steps;
                const float x = xAt (u);
                const float y = envelopeY (sampleedit::envelopeAt (edit_, u));
                if (! started)
                {
                    top.startNewSubPath (x, y);
                    started = true;
                }
                else
                {
                    top.lineTo (x, y);
                }
            }

            if (started)
            {
                // One stroke, deliberately. There used to be a mirrored copy of
                // this envelope below it, and it was wrong twice over. It was
                // made with juce::AffineTransform::verticalFlip, whose argument
                // is a *height* and not a mirror line - its matrix is
                // {1,0,0, 0,-1,height}, so it reflects about height/2, and
                // handing it `getCentreY()` (a line) therefore put the copy at
                // a quarter of the box instead of at the middle. Measured on
                // d38d032: the stray outline sat 21px under the top of the
                // picture, drawn across the sample, reading as a symmetric shape
                // that is not there. And it was never information: the ceiling
                // and the filled band already say how much is being taken off.
                g.setColour (accent_.base.brighter (0.35f).withAlpha (0.80f));
                g.strokePath (top, juce::PathStrokeType (1.2f));
            }

            // Unity's line, and always drawn: it is where 0 dB sits on the axis,
            // and the one line the level grip rides. Without it the grip would
            // float over the waveform with nothing to say what it is a level
            // *of*. Grey and dashed, because it is a reference - the accent is
            // the sound, and two things of the same colour would read as one.
            {
                const float uy = unityY (edit_.levelDb);
                const float dashes[] = { 3.0f, 3.0f };
                g.setColour (osui::kBodyText.withAlpha (edit_.isDefault() ? 0.35f : 0.60f));
                g.drawDashedLine (juce::Line<float> (left, uy, right, uy), dashes, 2, 1.0f);
            }

            // The trim edge is its own handle, and it is the height of the
            // picture rather than a line with a flag on top.
            //
            // It was a 1.5px line plus a triangle on the ceiling, and on the
            // page that read as a gridline with a marker dropped on it: the
            // line was too thin to look like something to take hold of, and
            // the marker sat in the one place a zero-length fade also parks
            // its grip. A bar the height of the picture says the edge is a
            // thing and that it can be grabbed anywhere along it - and being
            // vertical it cannot be confused with the other line in here, the
            // unity reference, which is grey, dashed and horizontal.
            for (int side = 0; side < 2; ++side)
            {
                const bool isIn = (side == 0);
                const float x = isIn ? xin : xout;
                const bool hot = hover_ == (isIn ? Grip::trimIn : Grip::trimOut);

                //  Held inside the picture. A trim of 0 puts the edge exactly
                //  on the border, and a bar centred there spends half its width
                //  outside the frame - where it is clipped, so the handle reads
                //  as half as thick as the one on the other side.
                auto bar = juce::Rectangle<float> (kTrimW, w.getHeight())
                               .withCentre ({ x, w.getCentreY() });
                bar.setX (juce::jlimit (w.getX(), w.getRight() - kTrimW, bar.getX()));

                g.setColour (osui::kTextBg.withAlpha (hot ? 0.96f : 0.80f));
                g.fillRoundedRectangle (bar, kTrimW * 0.5f);
                g.setColour (accent_.base.withAlpha (hot ? 0.95f : 0.55f));
                g.drawRoundedRectangle (bar.reduced (0.5f), kTrimW * 0.5f, 1.0f);
            }

            for (int side = 0; side < 2; ++side)
            {
                const bool isIn = (side == 0);
                const auto c = fadeCentre (isIn);
                const bool hot = hover_ == (isIn ? Grip::fadeIn : Grip::fadeOut);
                g.setColour (osui::kTextBg.withAlpha (0.92f));
                g.fillEllipse (juce::Rectangle<float> (kHandleR * 2.0f, kHandleR * 2.0f).withCentre (c));
                g.setColour (accent_.base.brighter (hot ? 0.95f : 0.45f));
                g.fillEllipse (juce::Rectangle<float> (kHandleR * 1.5f, kHandleR * 1.5f).withCentre (c));
            }

            //  The shape's handle, sitting on the curve it is shaping. A ring
            //  rather than a filled dot, so "how long the fade is" and "how the
            //  fade is shaped" stay two things on sight: the fade's own dot is
            //  where the fade ends, and this one is on the line in between.
            for (int side = 0; side < 2; ++side)
            {
                const bool isIn = (side == 0);
                if (! curveGripShown (isIn))
                    continue;

                const bool hot = hover_ == (isIn ? Grip::curveIn : Grip::curveOut);
                const auto box = juce::Rectangle<float> (kHandleR * 2.0f, kHandleR * 2.0f)
                                     .withCentre (curveGripCentre (isIn));
                g.setColour (osui::kTextBg.withAlpha (0.92f));
                g.fillEllipse (box);
                g.setColour (accent_.base.brighter (hot ? 0.95f : 0.55f));
                g.drawEllipse (box.reduced (1.2f), hot ? 2.2f : 1.5f);
            }

            {
                const auto c = levelCentre();
                const bool hot = hover_ == Grip::level;
                const float outer = hot ? 7.0f : 6.0f;
                juce::Path shell;
                shell.addQuadrilateral (c.x, c.y - outer, c.x + outer, c.y,
                                        c.x, c.y + outer, c.x - outer, c.y);
                g.setColour (osui::kTextBg.withAlpha (0.92f));
                g.fillPath (shell);

                juce::Path core;
                core.addQuadrilateral (c.x, c.y - 4.2f, c.x + 4.2f, c.y,
                                       c.x, c.y + 4.2f, c.x - 4.2f, c.y);
                g.setColour (accent_.base.brighter (hot ? 0.95f : 0.5f));
                g.fillPath (core);
            }

            //  The reset glyph and the export crosshair used to be drawn here,
            //  in the top 24px of this picture. They are the name strip's now
            //  (WavetableBar::paintGlyph), which is what let waveArea() give the
            //  waveform back the strip's height - and what stopped a press on a
            //  zero-length fade's grip from landing on the crosshair instead.
        }

        // ---- gestures --------------------------------------------------------
        void mouseMove (const juce::MouseEvent& e) override
        {
            if (! interactive_)
                return;

            const Grip g = gripAt (e.position);
            if (g == hover_)
                return;
            hover_ = g;
            setMouseCursor (cursorFor (g));
            setTooltip (tooltipFor (g));
            repaint();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hover_ == Grip::none)
                return;
            hover_ = Grip::none;
            setTooltip (tooltipFor (Grip::none));
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! interactive_)
                return;

            pressGrip_ = gripAt (e.position);
            pressAt_ = e.position;
            startDb_ = edit_.levelDb;
            //  Both curve handles share the one anchor, because neither is ever
            //  dragged in the same gesture as the other: only the grip that was
            //  pressed reads it, and that grip already says which edge it is.
            startCurve_ = (pressGrip_ == Grip::curveOut) ? edit_.curveOut : edit_.curveIn;
            dragging_ = false;

            if (pressGrip_ == Grip::none)
            {
                //  The right button is the picture's menu and nothing else. It
                //  has one entry today (Save as), and the press must not fall
                //  through to the audition: a right press on the waveform used to
                //  be swallowed silently - which was fine while there was nothing
                //  there, and is not fine now that there is.
                if (e.mods.isPopupMenu())
                {
                    if (waveArea().contains (e.position))
                    {
                        if (moddrag::traceEnabled())
                            moddrag::trace ("samplemenu at "
                                            + juce::String (e.getScreenPosition().x) + ","
                                            + juce::String (e.getScreenPosition().y));
                        showWaveMenu (e.getScreenPosition());
                    }
                    else if (moddrag::traceEnabled())
                    {
                        const auto w = waveArea();
                        moddrag::trace ("samplemenu refused outside the picture at "
                                        + juce::String (juce::roundToInt (e.position.x)) + ","
                                        + juce::String (juce::roundToInt (e.position.y))
                                        + " area " + juce::String (juce::roundToInt (w.getX())) + ","
                                        + juce::String (juce::roundToInt (w.getY())) + ","
                                        + juce::String (juce::roundToInt (w.getWidth())) + ","
                                        + juce::String (juce::roundToInt (w.getHeight())));
                    }
                    return;
                }

                //  A press that missed every handle auditions the clip while it
                //  is held. It is the one gesture on this picture that is not
                //  an edit, and the only one a click could not have meant:
                //  nothing was grabbed, so there is nothing for the press to be
                //  silent about - and holding is what separates "I meant to
                //  hear this" from "I clicked past the picture".
                //
                //  The same `interactive_` gate the grips use is read here
                //  rather than a second condition: the OSC train's readout, the
                //  live take and the zone table all stand this editor down, and
                //  none of them has a picture to audition.
                //  Which PCM: the picture's own. On the SAMPLE page that is the
                //  engine's selected zone; on the REC page it is the take this
                //  view was handed by setTake(), and asking the processor for a
                //  zone there used to audition the *noise layer's* sample -
                //  a different file entirely, and silence if none was loaded.
                //  The take path also hands over the edit, because a take's
                //  trim/fades/level exist only as "this is what gets exported".
                if (waveArea().contains (e.position))
                {
                    const bool take = takeMode_ && hasTake();

                    if (take)
                        proc_.startTakePreview (pcm_.buffer, pcm_.sampleRate, edit_);
                    else
                        proc_.startSamplePreview();

                    previewing_ = true;
                    if (moddrag::traceEnabled())
                        moddrag::trace ("samplepreview on at "
                                        + juce::String (juce::roundToInt (e.position.x))
                                        + "," + juce::String (juce::roundToInt (e.position.y))
                                        + " src " + (take ? "take" : "zone"));
                }
                else if (moddrag::traceEnabled())
                {
                    //  Written for the refusal rather than for the press: "I
                    //  held the picture and nothing happened" has three causes -
                    //  the press never arrived, it arrived outside the picture,
                    //  or it arrived on the picture and the audition was
                    //  declined - and the trace before this line can only tell
                    //  the first from the other two.
                    const auto p = e.position;
                    const auto w = waveArea();
                    moddrag::trace ("samplepreview refused at "
                                    + juce::String (juce::roundToInt (p.x)) + ","
                                    + juce::String (juce::roundToInt (p.y))
                                    + " area " + juce::String (juce::roundToInt (w.getX())) + ","
                                    + juce::String (juce::roundToInt (w.getY())) + ","
                                    + juce::String (juce::roundToInt (w.getWidth())) + ","
                                    + juce::String (juce::roundToInt (w.getHeight())));
                }
                return;
            }

            // A press that grabs the wrong grip does not look like anything: the
            // edit simply does not change, or changes the wrong way. The name is
            // written down where the gesture actually starts.
            if (moddrag::traceEnabled())
                moddrag::trace ("fxedit press " + juce::String (gripName (pressGrip_))
                                + " at " + juce::String (juce::roundToInt (e.position.x))
                                + "," + juce::String (juce::roundToInt (e.position.y)));

            // A right click on a fade picks its shape instead of starting a drag:
            // three shapes have no place on a 620px strip, and a menu on the grip
            // is where the user's hand already is.
            if (e.mods.isPopupMenu())
            {
                if (pressGrip_ == Grip::fadeIn || pressGrip_ == Grip::fadeOut)
                    showCurveMenu (pressGrip_ == Grip::fadeIn);
                pressGrip_ = Grip::none;
                return;
            }

            ensurePcm();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (pressGrip_ == Grip::none)
                return;

            //  The export is no longer one of these. It handed the file to the
            //  OS and never saw a mouse up, which is why it needed a latch of
            //  its own; that latch lives with the button now (Zone::dragFired_),
            //  up in the strip.
            dragging_ = true;
            switch (pressGrip_)
            {
                case Grip::trimIn:   setTrim (true,  e.position, e.mods.isAltDown()); break;
                case Grip::trimOut:  setTrim (false, e.position, e.mods.isAltDown()); break;
                case Grip::fadeIn:   setFade (true,  e.position); break;
                case Grip::fadeOut:  setFade (false, e.position); break;
                case Grip::curveIn:  setCurve (true,  e.position); break;
                case Grip::curveOut: setCurve (false, e.position); break;
                case Grip::level:    setLevel (e.position); break;
                default: break;
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            stopPreview();
            pressGrip_ = Grip::none;
            dragging_ = false;
        }

        //  One place that ends the audition. The release is the usual caller,
        //  but the picture can also lose the mouse without one - the zone table
        //  taking the rectangle, the page changing, the editor closing - and a
        //  preview left running has no way to be stopped by a hand that is no
        //  longer holding anything down.
        void stopPreview()
        {
            if (! previewing_)
                return;
            previewing_ = false;
            proc_.stopSamplePreview();

            //  The peak is what makes this line worth reading. "The press was
            //  heard" and "the press arrived and the preview played nothing"
            //  look identical in a trace that only records the two events, and
            //  they are the two ways this feature fails. It is read here rather
            //  than after the release ramp because the ramp is five
            //  milliseconds of the tail, and a press that was loud for its whole
            //  length has already been measured by then.
            if (moddrag::traceEnabled())
                moddrag::trace ("samplepreview off peak "
                                + juce::String (proc_.samplePreviewPeak(), 5));
        }

        void visibilityChanged() override
        {
            if (! isVisible())
                stopPreview();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (! interactive_)
                return;

            // The only undo this version has, and the only one a couple of handles
            // needs: put the thing that was grabbed back where it started.
            switch (gripAt (e.position))
            {
                case Grip::level:    edit_.levelDb = 0.0f; editChanged(); break;
                case Grip::trimIn:   edit_.in = 0.0f;      editChanged(); break;
                case Grip::trimOut:  edit_.out = 1.0f;     editChanged(); break;
                //  Back to the straight line, which is the one shape both old
                //  menus called the default and the one a drag reads as "no
                //  curve".
                case Grip::curveIn:  edit_.curveIn  = 0.0f; editChanged(); break;
                case Grip::curveOut: edit_.curveOut = 0.0f; editChanged(); break;
                default: break;
            }
        }

        // ---- dropping an audio file on the picture ---------------------------
        //  The name strip's list was the only way a sample got in, and it is
        //  one folder: the sample you already have on the desktop is not in it,
        //  and neither is anything a colleague just sent. A drop takes the file
        //  straight off the drag source, which is the same file the export grip
        //  hands out - the gesture, in the other direction.
        //
        //  The gate is `interactive_`, the same one the grips use, and for the
        //  same reason: this view is also the OSC train's 58px SMP readout and
        //  the REC page's take, and neither has an engine sample to replace.
        //  Size is what decides - a picture too small to edit is a picture too
        //  small to drop onto.
        //
        //  Nothing is decoded here. loadSample() hands the path to the engine,
        //  which is the same call the list's menu makes, so a dropped file and a
        //  picked file cannot end up in two different states.
        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            if (takeMode_ || ! interactive_)
                return false;

            for (const auto& f : files)
                if (f.endsWithIgnoreCase (".wav")  || f.endsWithIgnoreCase (".aif")
                    || f.endsWithIgnoreCase (".aiff") || f.endsWithIgnoreCase (".flac")
                    || f.endsWithIgnoreCase (".ogg") || f.endsWithIgnoreCase (".mp3"))
                    return true;

            return false;
        }

        // Enter and exit only: the highlight is the whole picture, so there is
        // nothing to move as the pointer travels across it.
        void fileDragEnter (const juce::StringArray&, int, int) override { setDropHot (true); }
        void fileDragMove  (const juce::StringArray&, int, int) override {}
        void fileDragExit  (const juce::StringArray&) override          { setDropHot (false); }

        void filesDropped (const juce::StringArray& files, int, int) override
        {
            // Cleared first, and from here rather than from fileDragExit: a drop
            // that lands is not always preceded by an exit, and a highlight left
            // on after the sample has loaded is a picture claiming a drag is
            // still in flight.
            setDropHot (false);

            // The first file that is actually on disk, not files[0]. Dropping a
            // selection delivers everything in it, and taking the first entry
            // would make which sample you get depend on the order the OS
            // happened to list them in.
            for (const auto& f : files)
            {
                const juce::File file (f);
                if (file.existsAsFile())
                {
                    loadSample (file);
                    return;
                }
            }
        }

        void setDropHot (bool hot)
        {
            if (hot == dropHot_)
                return;
            dropHot_ = hot;
            repaint();
        }

        // Drawn over everything the view has, because the whole picture is what
        // the file will replace - so the whole picture is what says a file is
        // arriving. A ring rather than a fill: the waveform under it is still
        // the sample you are about to lose, and covering it up would be the one
        // thing a confirmation must not do.
        void paintOverChildren (juce::Graphics& g) override
        {
            if (! dropHot_)
                return;

            g.setColour (accent_.base.withAlpha (0.85f));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.5f), 4.0f, 1.6f);
        }

        static constexpr int kBarHeight    = 17;      // matches WaveView's own bar
        static constexpr int kBarMinHeight = 90;      // shorter: the picture goes alone
        static constexpr int kBarMinWidth  = 150;
        static constexpr float kBoostDecay = 0.9f;    // vital's SampleViewer numbers
        static constexpr float kSpeedDecayMult = 5.0f;
        static constexpr float kBoostFloor = 0.02f;   // below this a segment is spent

        static constexpr float kAxisStrip = 14.0f;          // spine + ticks + numbers
        static constexpr float kAxisTickH = 4.0f;           // how far a tick drops
        static constexpr float kAxisLabelH = 10.0f;         // the number's own box
        static constexpr float kAxisLabelMinSpacing = 34.0f;
        static constexpr float kAxisMinPlotH = 40.0f;       // shorter: no ruler at all

        // ---- the editor's measures ------------------------------------------
        //  The floor is a picture tall enough for eight grips to be eight things
        //  rather than a smear. The OSC train's SMP tab is 58px, which is exactly
        //  the case this pair of numbers exists to exclude.
        static constexpr float kEditMinHeight  = 150.0f;
        static constexpr float kEditMinWidth   = 240.0f;
        static constexpr float kGripR          = 10.0f;   // grab radius of a round grip
        static constexpr float kTrimBand       = 7.0f;    // half-width of a trim line's band
        //  What the trim edge is drawn as. The band above is what the press
        //  accepts and this is what the eye is offered, so the ink is inside
        //  the target: a handle narrower than the band is a control with slack,
        //  a handle wider than it is a control that looks easier to grab than
        //  it is.
        static constexpr float kTrimW          = 6.0f;
        static constexpr float kHandleR        = 4.6f;    // what a round grip is drawn as
        static constexpr float kParkOffset     = 11.0f;   // where a zero-length fade waits
        //  How far a shape handle moves the curve per pixel, and how wide a fade
        //  has to be before it gets one at all. The gap is a little over the two
        //  grab radii: below it the shape's dot and the length's dot would be one
        //  press, and the loser of that contest looks like a dead gesture.
        //
        //  The rate was 0.012 first, and the probe caught what that meant: the
        //  whole range is two units, so at 0.012 it took 167px of travel to cross
        //  it, while the picture is 199px tall and the handle sits 84px from the
        //  top when it is at the slow end - the two extremes were not reachable
        //  from one another in a single gesture at all. At 0.02 the crossing is
        //  100px, which is a comfortable half of the picture and still fine
        //  enough to land on a shape by eye.
        static constexpr float kCurveSens      = 0.02f;   // curve units per pixel
        static constexpr float kCurveGripGap   = 26.0f;   // narrower fades have no shape dot
        //  The gain axis, in one place. kAmpBase is how much of the plot's height
        //  a full-scale waveform reaches from the middle line - the same 0.46 the
        //  envelope has always used. Both the axis and the waveform's own scale
        //  are read off the edit's dB range (sampleedit::kMinDb .. kMaxDb), so
        //  there is no second pair of numbers here to fall out of step with it.
        static constexpr float kAmpBase        = 0.46f;
        static constexpr int   kSnapWindow     = 256;     // how far a trim edge may be pulled
        static constexpr int   kMinTrimSamples = 64;      // a trim smaller than this is silent

        std::vector<float> peaks_;
        std::vector<float> boost_;   // the played-region highlight, one entry per peak
        int shownLength_ = -1;
        int shownRate_ = -1;
        juce::String shownName_;
        float phase_ = 0.0f;         // the last tick's position: the trail's delta
        bool wasPlaying_ = false;
        //  Whether the name bar is on screen. Read by refreshCaption, because a
        //  bar already spelling the sample out is the reason the caption under it
        //  does not have to - and by resized, which keeps the caption's row even
        //  when it is empty so the picture does not move when an edit fills it.
        bool barShown_ = false;
        WavetableBar bar_ { kAccentOsc.base };

        // The list the bar's [n/m] pill opens. A child of this view, invisible
        // until it is asked for - see the note above ZonePicker for why it is
        // not a juce::PopupMenu, and why taking the whole picture while it is up
        // is the behaviour rather than an accident.
        ZonePicker picker_ { kAccentOsc.base };

        // ---- the editor's state ----------------------------------------------
        sampleedit::Edit edit_;
        sampleedit::Pcm  pcm_;          // a copy of the selected zone, taken on demand
        juce::String pcmPath_;          // the path the sync last saw - its own stale-check
        //  Who pcm_ belongs to: which row, and which load of the sample. Two
        //  numbers rather than a path, because a path is one per instrument while
        //  the audio is one per zone - see ensurePcm. -1 means "nothing decoded".
        int pcmZone_ = -1;
        int pcmVersion_ = -1;
        // The zone table as of the last sync. A snapshot - see zonesFromEngine -
        // rebuilt only when one of the two things that can change it has: the
        // engine republished the table, or the selection moved. Both are cheap
        // integers, which is the point: the rebuild is a handful of strings and
        // would be wasted on the many ticks where nothing about the table moved.
        sampleedit::ZoneTable zones_;
        int zonesBankVersion_ = -1;
        int zonesSelected_ = -1;
        // The sample's own load counter at the last sync: a preset load replaces
        // the audio without naming a file, which is the case a path cannot see.
        int sampleVersion_ = -1;
        // Set by setTake(). Everything below that reads the engine, the bar or a
        // path is gated on it, because in this mode none of the three exist: the
        // pcm_ above holds the take, and the name is the page's.
        bool takeMode_ = false;
        juce::String takeName_;

        //  The Save as dialog, held because launchAsync's callback is still live
        //  when saveEditedSampleAs() returns: a stack temporary would be
        //  destroyed under it and the user's answer would never arrive.
        std::unique_ptr<juce::FileChooser> chooser_;

        //  A take that has not finished yet. The pointers are the *recorder's*,
        //  not this view's - see TakeRecorder::liveWritten - and they are only
        //  read up to liveSamples_, which is the count that came with them. Both
        //  go null the moment the take is handed over, so live() is also the
        //  answer to "is this view reading someone else's buffer".
        const float* liveLeft_  = nullptr;
        const float* liveRight_ = nullptr;
        int liveSamples_ = 0;
        std::vector<float> liveScratch_;   // the live envelope's second channel
        bool interactive_ = false;      // set from the box's size in resized()
        //  A press on the picture itself is auditioning it. Kept here as well
        //  as in the engine so the half that can end the gesture - the release,
        //  the page going away - knows whether there is one to end.
        bool previewing_ = false;
        bool dropHot_ = false;          // a file is over the picture (see fileDragEnter)
        Grip hover_ = Grip::none;
        Grip pressGrip_ = Grip::none;
        juce::Point<float> pressAt_;
        float startDb_ = 0.0f;
        float startCurve_ = 0.0f;   // whichever curve handle the press landed on
        bool dragging_ = false;
        mutable juce::uint32 lastPublish_ = 0;   // the trace is throttled, not the state
    };

    // ========================================================================
    //  Random source.
    //
    //  A random source has no buffer in the engine, so there is no shape to
    //  read back the way there is for an LFO - but it does publish its own
    //  output, one status output per modulator, under the modulator's name
    //  (synth_voice_handler.cpp:108-113). That readout is a single number per
    //  block rather than a cycle, so what a picture of it has to be is a
    //  *history*: the last few seconds of the value, sampled once a tick, with
    //  the newest sample at the right-hand edge.
    //
    //  The style's own shape stays behind that trace, as a ghost. Not
    //  decoration: the readout only exists while a voice is sounding, so on an
    //  idle synth - which is the state this tile is usually looked at in - the
    //  live layer has nothing to say and the tile would be an empty groove.
    //  It is also the only picture of what a *style* does, since the style
    //  itself is a menu below and a menu can say "Perlin" but not show it.
    // ========================================================================
    class RandomShapeView : public EngineView
    {
    public:
        RandomShapeView (ErraSynthAudioProcessor& p, int randomNumber)
            : EngineView (p, kAccentRandom),
              randomNumber_ (randomNumber),
              // Index 0 is the bare "random" source. The four random LFOs are
              // "random_1" .. "random_4"; the fifth is the engine's TriggerRandom,
              // whose name carries no number and which owns no parameters at all -
              // one value drawn per note and held for the whole of it. Its name is
              // built once here and used for everything below: the parameter it
              // would have read, the status output it does read, and the trace
              // line it publishes.
              source_ (randomNumber > 0 ? "random_" + std::to_string (randomNumber)
                                        : std::string ("random")),
              param_ (randomNumber > 0 ? source_ + "_style" : std::string())
        {
            setTooltip (hasStyle()
                ? juce::String ("This random's own output over the last few seconds, drawn "
                                "over a ghost of the shape its style produces. The trace "
                                "only moves while a note is sounding - the engine publishes "
                                "no readout otherwise.")
                : juce::String ("This source's own output over the last few seconds. The "
                                "engine draws one value per note and holds it for the whole "
                                "note, so the trace steps on each key and stays flat while "
                                "it is held. It only moves while a note is sounding - the "
                                "engine publishes no readout otherwise."));
            syncFromEngine();
        }

        void syncFromEngine() override
        {
            // The style is read first and the legend rebuilt only when it moves.
            // It is no longer an early return for the whole function: the history
            // advances on every tick, and a gate that only opened when the style
            // changed would freeze the trace behind it.
            //
            //  The bare "random" has no style to read and no shape to preview, so
            //  this whole block is skipped and the legend stays empty - which is
            //  what tells drawPlot not to draw a ghost under the trace. The trace
            //  below is the same either way: it is the reading, and the reading is
            //  the part that exists for both.
            if (hasStyle())
            {
                const int style = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, param_)));
                if (style != style_ || legend_.empty())
                {
                    style_ = style;
                    legend_ = build (style);

                    if (const auto* d = detailsFor (param_))
                        if (d->string_lookup != nullptr && style <= juce::roundToInt (d->max - d->min))
                            setCaption (juce::String (d->string_lookup[style]));
                    repaint();
                }
            }

            // ---- the live trace ---------------------------------------------
            //
            // Nothing to draw and nothing to claim when the engine has no
            // readout: every status output in the voice handler is cleared at
            // zero voices (synth_voice_handler.cpp:317-319), so an idle synth is
            // not a random that has settled at zero. What is held on screen is
            // the last trace, dimmed - a flat line at zero would be a statement
            // the engine never made.
            const float value = proc_.randomValue (source_);

            if (value >= 0.0f)
            {
                if ((int) history_.size() != kHistory)
                {
                    // The first live sample seeds the whole window, so the trace
                    // starts as a line at the current value rather than as a
                    // ramp up from wherever index zero happened to be.
                    history_.assign ((size_t) kHistory, value);
                    head_ = 0;
                }

                history_[(size_t) head_] = juce::jlimit (0.0f, 1.0f, value);
                head_ = (head_ + 1) % kHistory;
                live_ = true;
                idleTicks_ = 0;
                repaint();
            }
            else if (live_ || idleTicks_ < kIdleTicks)
            {
                // Nothing sounding - or a modulator the engine has stopped.
                // `live_` has to fall here and not merely stay behind a dimming
                // counter: the flag is what the trace line reports, and a flag
                // that never cleared would say the readout was still arriving
                // long after the engine had stopped sending one.
                //
                // The trace keeps its last shape and cools: over half a second,
                // so a stopped note reads as a stop, then it holds rather than
                // fading to nothing. Erasing it would throw away the only record
                // of what the random was doing, which is what someone looks at
                // the tile for once they have stopped playing.
                live_ = false;
                if (idleTicks_ < kIdleTicks)
                    ++idleTicks_;
                repaint();
            }

            // What the trace is made of, for the same reason the two above
            // publish theirs: "the tile is live" is a claim about a picture, and
            // the four numbers are what it can actually be checked against.
            //  Named by the source the reading came from, so the bare "random"
            //  publishes `modsweep random …` and not an index it does not have.
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("modsweep  " + juce::String (source_)
                                + "  hist " + juce::String ((int) history_.size())
                                + "  value " + juce::String ((int) history_.size() == kHistory
                                                                 ? sampleAt (kHistory - 1)
                                                                 : -1.0f, 4)
                                + "  live " + juce::String (live_ ? 1 : 0)
                                + "  idle " + juce::String (idleTicks_));
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 4.0f || r.getHeight() < 6.0f)
                return;

            // 0 at the bottom edge, 1 at the top: the engine's own range for this
            // modulator (random_lfo.cpp:160 maps its output the same way), and the
            // range the legend was always drawn in.
            auto yAt = [&] (float v)
            {
                return r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, v);
            };

            // A source with no style has no ghost to sit the trace on, and before
            // the first note it has no trace either - so without this the tile
            // would be an empty rectangle, which reads as a view that failed to
            // draw rather than as a reading that has not arrived. It gets the same
            // neutral centre line the envelope and LFO tiles keep: the body
            // colour, not the accent, so it is a grid mark and never a value.
            if (! hasStyle())
            {
                g.setColour (osui::kBody.withAlpha (0.35f));
                g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());
            }

            // ---- the style's own shape, as a ghost --------------------------
            if (legend_.size() > 1)
            {
                const int n = (int) legend_.size();
                juce::Path ghost;
                for (int i = 0; i < n; ++i)
                {
                    const juce::Point<float> at (r.getX() + r.getWidth() * (float) i / (float) (n - 1),
                                                 yAt (legend_[(size_t) i]));
                    if (i == 0) ghost.startNewSubPath (at);
                    else        ghost.lineTo (at);
                }

                // One thin pass, not the two-stroke headline it used to be: the
                // ghost's job is now to be recognised *underneath* the trace, and
                // anything heavier competes with the thing being measured.
                g.setColour (accent_.base.withAlpha (0.16f));
                g.strokePath (ghost, juce::PathStrokeType (1.0f));
            }

            if ((int) history_.size() != kHistory)
                return;

            // ---- the trace, oldest first ------------------------------------
            //
            // Brightness is age: the newest sample is the playhead and the history
            // fades behind it. That is the statement the sample page's trail makes
            // about the last second of playback, said about the last few seconds of
            // a value instead - which is what a sweep shadow *is* on a display whose
            // x axis is already time. Drawn in runs rather than as one stroked path
            // because the alpha has to change along it, and a single stroke has a
            // single colour.
            const float dim = live_ ? 1.0f
                                    : 1.0f + (kIdleDim - 1.0f) * (float) idleTicks_
                                                 / (float) kIdleTicks;
            const float step = r.getWidth() / (float) (kHistory - 1);
            constexpr int kPerRun = kHistory / kRuns;

            for (int run = 0; run < kRuns; ++run)
            {
                const int j0 = run * kPerRun;
                const int j1 = (run + 1 == kRuns) ? kHistory - 1 : j0 + kPerRun;

                juce::Path seg;
                for (int j = j0; j <= j1; ++j)
                {
                    const juce::Point<float> at (r.getX() + step * (float) j, yAt (sampleAt (j)));
                    if (j == j0) seg.startNewSubPath (at);
                    else         seg.lineTo (at);
                }

                const float age = (float) j1 / (float) (kHistory - 1);
                g.setColour (accent_.base.withAlpha ((kOldestAlpha
                                                      + (1.0f - kOldestAlpha) * age) * dim));
                g.strokePath (seg, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
            }

            // Where the trace is being written, so "now" is something you can see
            // rather than something you infer from which end is brighter. Held a
            // dot's radius inside the right edge: the newest sample *is* the right
            // edge, and a marker drawn half outside it reads as a clipping bug
            // rather than as a marker.
            const juce::Point<float> now (r.getRight() - 4.0f, yAt (sampleAt (kHistory - 1)));
            g.setColour (osui::kTextBg);
            g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (now));
            g.setColour (accent_.base.withAlpha (dim));
            g.fillEllipse (juce::Rectangle<float> (4.5f, 4.5f).withCentre (now));
        }

    private:
        // Deterministic, so the legend does not flicker between frames, and
        // driven by the same style index the engine reads.
        static std::vector<float> build (int style)
        {
            constexpr int kPoints = 96;
            std::vector<float> out ((size_t) kPoints, 0.5f);
            std::uint32_t seed = 0x9e3779b9u;
            auto next = [&seed]
            {
                seed = seed * 1664525u + 1013904223u;
                return (float) ((seed >> 8) & 0xffff) / 65535.0f;
            };

            float value = next();
            for (int i = 0; i < kPoints; ++i)
            {
                const float t = (float) i / (float) (kPoints - 1);
                switch (style)
                {
                    case 0:                                   // Perlin: a slow wander
                        value = juce::jlimit (0.0f, 1.0f, value + (next() - 0.5f) * 0.16f);
                        out[(size_t) i] = value;
                        break;
                    case 1:                                   // Sample & hold: steps
                        if (i % 12 == 0)
                            value = next();
                        out[(size_t) i] = value;
                        break;
                    case 2:                                   // Sine interpolate
                    {
                        if (i % 12 == 0)
                            value = next();
                        const float phase = (float) (i % 12) / 12.0f;
                        const float eased = 0.5f - 0.5f * std::cos (phase * juce::MathConstants<float>::pi);
                        const float previous = (i / 12 > 0) ? out[(size_t) juce::jmax (0, i - i % 12)] : value;
                        out[(size_t) i] = previous + (value - previous) * eased;
                        break;
                    }
                    default:                                  // Lorenz: chaotic
                    {
                        static const float lorenz[8] = { 0.18f, 0.74f, 0.35f, 0.92f,
                                                         0.46f, 0.12f, 0.66f, 0.28f };
                        const float a = lorenz[(i / 6) % 8];
                        const float b = lorenz[(i / 6 + 3) % 8];
                        const float blend = (float) (i % 6) / 6.0f;
                        out[(size_t) i] = a + (b - a) * blend;
                        break;
                    }
                }
                juce::ignoreUnused (t);
            }
            return out;
        }

        // Index `j` counts from the oldest sample, so the drawing never has to
        // know where the ring's write head is - the offset is unwrapped here.
        float sampleAt (int j) const
        {
            return history_[(size_t) ((head_ + j) % kHistory)];
        }

        // Six seconds at the editor's 30Hz tick - long enough to see a slow
        // Perlin wander turn over, short enough that a step change is still
        // visible as a step rather than as a slope.
        static constexpr int kHistory = 180;
        static constexpr int kRuns = 36;            // kHistory / kRuns = 5 samples a run
        static constexpr int kIdleTicks = 18;       // ~0.6s of cooling before it holds
        static constexpr float kIdleDim = 0.40f;    // how far it cools
        static constexpr float kOldestAlpha = 0.16f;

        // Whether this source has a style parameter to read and a shape to
        // preview. False only for the bare "random", which has neither.
        bool hasStyle() const { return ! param_.empty(); }

        int randomNumber_ = 1;
        std::string source_;
        std::string param_;
        int style_ = -1;
        std::vector<float> legend_;
        std::vector<float> history_;   // ring: head_ is the oldest, head_ - 1 the newest
        int head_ = 0;
        bool live_ = false;
        int idleTicks_ = kIdleTicks;
    };

    // ========================================================================
    //  Performance source.
    //  Pitch wheel, mod wheel, velocity and friends have no parameters and no
    //  shape - they are whatever the player is doing. Where the engine also
    //  exposes the same name as a control the current position is drawn; where
    //  it does not, the tile says so rather than pretending to a value.
    // ========================================================================
    class PerfGlyphView : public EngineView
    {
    public:
        PerfGlyphView (ErraSynthAudioProcessor& p, std::string source, juce::String label)
            : EngineView (p, osui::kAccentEngine),
              source_ (std::move (source)), label_ (std::move (label))
        {
            live_ = detailsFor (source_) != nullptr;
            setCaption (live_ ? label_ : label_ + "   (live)");
            syncFromEngine();
        }

        void syncFromEngine() override
        {
            if (! live_)
                return;
            const float value = juce::jlimit (0.0f, 1.0f, engineRawValue (proc_, source_));
            if (std::abs (value - value_) < 0.002f)
                return;
            value_ = value;
            repaint();
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getHeight() < 6.0f)
                return;

            if (live_)
            {
                auto bar = r.reduced (r.getWidth() * 0.28f, 2.0f);
                g.setColour (osui::kBody.withAlpha (0.35f));
                g.fillRoundedRectangle (bar, 3.0f);
                auto filled = bar.withTop (bar.getBottom() - bar.getHeight() * value_);
                g.setColour (accent_.base.withAlpha (0.85f));
                g.fillRoundedRectangle (filled, 3.0f);
                return;
            }

            // No control behind it: a source that only exists while a key is
            // held. An arrow into a line is what that is.
            const auto c = r.getCentre();
            const float h = juce::jmin (r.getWidth(), r.getHeight()) * 0.34f;
            juce::Path arrow;
            arrow.startNewSubPath (c.x - h * 0.55f, c.y + h * 0.55f);
            arrow.lineTo (c.x + h * 0.55f, c.y - h * 0.55f);
            arrow.lineTo (c.x + h * 0.55f, c.y + h * 0.05f);
            arrow.lineTo (c.x + h * 0.05f, c.y - h * 0.55f);
            arrow.lineTo (c.x - h * 0.55f, c.y + h * 0.05f);
            arrow.closeSubPath();

            g.setColour (accent_.base.withAlpha (0.30f));
            g.fillPath (arrow);
            g.setColour (accent_.base);
            g.strokePath (arrow, juce::PathStrokeType (1.0f));
        }

    private:
        std::string source_;
        juce::String label_;
        bool live_ = false;
        float value_ = 0.0f;
    };

    // ========================================================================
    //  Filter response.
    //
    //  The one picture the FILTER page needs and did not have: which way the
    //  filter is pointing, where it is pointing and how much it is ringing.
    //
    //  Read from the parameters rather than from the audio, because the engine
    //  has no per-voice response to hand out and the parameters are what the
    //  user is turning anyway. That makes this a drawing OF the settings, at
    //  the resolution the poles give - an idealised curve, not a measurement.
    //  It moves the moment a knob moves, which is what it is for.
    //
    //  The style list is model-dependent in the engine (analog has five styles,
    //  diode two, comb six), so the caption names the model and this view
    //  picks the shape from the pair. filter_N_style is validated against a
    //  loose 0..9 range in ValueDetails, so the index is clamped here.
    // ========================================================================
    namespace filterdraw
    {
        enum class Kind { low, high, band, notch, peak, comb, formant, phaser };

        inline int numModels()
        {
            return 8;   // vital::constants::kNumFilterModels
        }

        inline int numStyles (int model)
        {
            switch (model)
            {
                case 4:  return 2;      // diode:   low shelf / low cut
                case 5:  return 3;      // formant: the mouth / AIUO / AOIE
                case 6:  return 6;      // comb:    six comb and flange variants
                case 7:  return 2;      // phaser:  positive / negative
                default: return 5;      // analog, dirty, ladder, digital
            }
        }

        inline juce::String styleName (int model, int style)
        {
            static const char* const analog[] = { "12dB", "24dB", "Notch Blend",
                                                  "Notch Spread", "B/P/N" };
            static const char* const diode[]  = { "Low Shelf", "Low Cut" };
            static const char* const formant[] = { "The Mouth", "AIUO", "AOIE" };
            static const char* const comb[]   = { "Low High Comb", "Low High Flange+",
                                                  "Low High Flange-", "Band Spread Comb",
                                                  "Band Spread Flange+", "Band Spread Flange-" };
            static const char* const phaser[] = { "Positive", "Negative" };

            switch (model)
            {
                case 4:  return style < 2 ? juce::String (diode[style]) : juce::String ("Low Cut");
                case 5:  return formant[juce::jlimit (0, 2, style)];
                case 6:  return comb[juce::jlimit (0, 5, style)];
                case 7:  return phaser[style != 0 ? 1 : 0];
                default: return analog[juce::jlimit (0, 4, style)];
            }
        }

        // Where the style pair points. Only the three plain styles are read as
        // blend-dependent; the modelled ones get the shape the model implies.
        inline Kind kindFor (int model, int style, float blend)
        {
            const int b = juce::jlimit (0, 2, juce::roundToInt (blend));
            switch (model)
            {
                case 5: return Kind::formant;
                case 6: return Kind::comb;
                case 7: return Kind::phaser;
                case 4: return style == 0 ? Kind::low : Kind::high;
                default: break;
            }

            if (style <= 1)                       // 12dB / 24dB
                return b == 0 ? Kind::low : (b == 2 ? Kind::high : Kind::band);
            if (style == 2)                       // notch blend
                return b == 1 ? Kind::notch : (b == 2 ? Kind::high : Kind::low);
            if (style == 3)                       // notch spread
                return Kind::notch;
            if (style == 4)                       // band / peak / notch
                return b == 0 ? Kind::band : (b == 1 ? Kind::peak : Kind::notch);
            return Kind::low;
        }

        // The resonance knob's Q, per model.
        //
        // The knob is normalised - resonance_percent is 0..1 - and every filter
        // turns that one number into Q by a different function. No two share
        // one:
        //
        //   model  filter      resonance_percent -> Q        where
        //   0      SallenKey   2.15 * sqrt(r)                sallen_key_filter.cpp:249-250
        //   1      Dirty       0.1 + 2.05 r                  dirty_filter.cpp:128
        //   2      Ladder      0.001 + 4.099 r               ladder_filter.cpp:105-109
        //                      (24dB and up: sin(r * pi/2))
        //   3      Digital     0.5 + 15.5 r^3                digital_svf.cpp:234-235
        //   4      Diode       0.7 + 16.3 r^3                diode_filter.cpp:104-105
        //
        // A single linear 0.5 -> 10 stood here for all five. It was nobody's
        // map: at the default resonance it drew Q 3.5 where Analog runs 1.2,
        // Dirty 0.75 and Digital 0.99, and at the top it drew 10 where Digital
        // runs 16 and Diode 17 - so it crossed the real curve rather than
        // overshooting it. See docs/G3_FFX_Q_VERIFY.md for the table.
        //
        // Two things are deliberately not folded in. Drive feeds Q on three of
        // these filters (Sallen-Key up to 1.1*r, Dirty 0.05, Ladder 5.0), but
        // this picture answers "where is the knob"; and Sallen-Key and Dirty
        // divide by tuneResonance() as the corner climbs (sallen_key_filter.h:33),
        // a frequency-dependent trim worth at most a few percent below 1kHz.
        // Both would make the same knob position draw different shapes in
        // different places, which is the one thing a response picture must not
        // do.
        inline double qFor (int model, int style, double reso)
        {
            const double r = juce::jlimit (0.0, 1.0, reso);
            const double cubed = r * r * r;

            switch (model)
            {
                // Analog is named Analog but the engine wires it to Sallen-Key
                // (filter_module.cpp), and it is the only square root here.
                case 0:  return 2.15 * std::sqrt (r);

                // The only map that does not start at zero.
                case 1:  return 0.1 + 2.05 * r;

                // 12dB is linear; from 24dB up the engine bends the knob
                // through a sine, because four poles need the Q earlier to keep
                // the same peak. Style 0 is the only 12dB arm.
                case 2:  return 0.001 + 4.099 * (style == 0
                                                     ? r
                                                     : std::sin (r * juce::MathConstants<double>::halfPi));

                case 3:  return 0.5 + 15.5 * cubed;

                case 4:  return 0.7 + 16.3 * cubed;

                // Formant, Comb and Phaser are not Q at all - kindFor sends
                // them to their own branches, which never ask. This is only a
                // shape for a model number the engine does not have.
                default: return 0.5 + 15.5 * cubed;
            }
        }

        // Magnitude of the idealised second-order section, in dB. `w` is the
        // frequency as a fraction of the corner.
        //
        // Comb and Phaser are deliberately NOT here. They are the two models
        // vital draws with a vertex shader, and an idealised magnitude cannot
        // stand in for them: the comb's shape comes from a saturating feedback
        // loop and the phaser's from a chain of all-pass sections, so the
        // "obvious" formula for either (a sine of w, a row of Gaussians) is a
        // picture of what a comb or a phaser is *called*, not of the response.
        // They are evaluated by filterdraw::combResponseDb /
        // filterdraw::phaserResponseDb from the shader's own uniforms, and a
        // caller that reaches here with one of those two kinds has gone wrong -
        // the flat 0dB of the default arm is the signal, not a fallback shape.
        inline double magnitudeDb (Kind kind, double w, double q, int order)
        {
            const double w2 = w * w;
            const double real = 1.0 - w2;
            const double imag = w / juce::jmax (0.05, q);
            const double denom = std::sqrt (real * real + imag * imag);

            double num = 1.0;
            switch (kind)
            {
                case Kind::low:    num = 1.0;        break;
                case Kind::high:   num = w2;         break;
                case Kind::band:   num = imag;       break;
                case Kind::notch:  num = std::abs (real); break;
                case Kind::peak:   num = denom;      break;      // flat, drawn by hand below
                default:           num = 1.0;        break;
            }

            double db = 20.0 * std::log10 (juce::jmax (1.0e-6, num / juce::jmax (1.0e-6, denom)));
            if (order >= 2 && (kind == Kind::low || kind == Kind::high))
                db *= 2.0;                       // 24dB is two of the same section
            return db;
        }

        // A shelf, in dB, as a function of `w` - the frequency as a fraction of
        // the corner. Flat on the far side, `gainDb` on the near one:
        //
        //   lowShelf    |H|^2 = (w^2 + A^2) / (w^2 + 1)      A at dc, 1 at infinity
        //   highShelf   |H|^2 = (A^2 w^2 + 1) / (w^2 + 1)    1 at dc, A at infinity
        //
        // First order, so the transition is gentle. A caller wanting the steeper
        // shelf an SVF makes asks for half the gain twice: the slope doubles and
        // the plateau still lands exactly on the knob, because two half-gains in
        // series is the gain. That is what the EQ and the reverb's own shelves
        // do - measured, it puts the plateau on the knob to 0.00 dB.
        inline double shelfDb (bool lowSide, double w, double gainDb)
        {
            const double a = std::pow (10.0, gainDb / 20.0);
            const double w2 = w * w;
            const double num = lowSide ? (w2 + a * a) : (a * a * w2 + 1.0);
            return 10.0 * std::log10 (juce::jmax (1.0e-9, num / (w2 + 1.0)));
        }

        // A bell - a peaking section - in dB. The analogue prototype puts A/Q in
        // the numerator where the denominator carries 1/(A*Q), so the response is
        // exactly `gainDb` at w = 1 and exactly 0 at both ends whatever the
        // width; `A = 10^(gainDb/40)` is what makes that come out, where a plain
        // A would put twice the knob on the centre.
        inline double peakDb (double w, double gainDb, double q)
        {
            const double a = std::pow (10.0, gainDb / 40.0);
            const double qq = juce::jmax (0.05, q);
            const double real = 1.0 - w * w;
            const double numImag = w * a / qq;
            const double denImag = w / (a * qq);
            const double num = std::sqrt (real * real + numImag * numImag);
            const double den = std::sqrt (real * real + denImag * denImag);
            return 20.0 * std::log10 (juce::jmax (1.0e-9, num / juce::jmax (1.0e-9, den)));
        }

        // ---- the comb and the phaser, ported from the shader -----------------
        //
        // Unlike every other response in this file, these two have no CPU
        // version to copy: vital draws them in a vertex shader over a
        // complex-valued transfer function, so the GLSL *is* the definition
        // (shaders.cpp:239-270 for the comb, :472-496 for the phaser). What
        // follows is that same arithmetic transcribed - a complex pair, the
        // four helpers the shader's own RESPONSE_TOOLS block defines
        // (shaders.cpp:54-97), then the two bodies line for line.
        //
        // Three things about these curves that are not like the curves above:
        //
        //   - the vertical value is 20*log10|H|, in dB. The shader maps it over
        //     [-30, +20] to colour (shaders.cpp:51-52, kept below as
        //     kShaderMinDb / kShaderMaxDb); what a *curve* is drawn against is
        //     the caller's business - see fxview::kPlotMinDb / kPlotMaxDb;
        //   - x is *not* a frequency. getCutoffRatio() turns the shader's
        //     position.x into a ratio against the cutoff, so the axis is
        //     position.x and a caller decides what its ends mean;
        //   - the comb reads position.y as well (shaders.cpp:262-263), a
        //     rounding selector. vital feeds it `(i / 3) % 2`
        //     (flanger_section.cpp:52), alternating the two denominators every
        //     three columns; `y` is an argument here, and 0.5 - the mean of the
        //     two things vital draws - is what a line through the points means.
        //
        // Both return dB so a caller can put them on whatever axis it has.

        static constexpr double kShaderMinDb = -30.0;
        static constexpr double kShaderMaxDb = 20.0;
        static constexpr double kShaderMinMidiNote = 8.0;
        static constexpr double kShaderMaxMidiNote = 137.0;

        struct Cplx
        {
            double re = 1.0, im = 0.0;
        };

        inline Cplx cMul (Cplx a, Cplx b)
        {
            return { a.re * b.re - a.im * b.im, a.im * b.re + a.re * b.im };
        }

        // complexReciprocal: conjugate over |a|^2.
        inline Cplx cRecip (Cplx a)
        {
            const double d = a.re * a.re + a.im * a.im;
            return { a.re / juce::jmax (1.0e-12, d), -a.im / juce::jmax (1.0e-12, d) };
        }

        inline Cplx cDiv (Cplx a, Cplx b) { return cMul (a, cRecip (b)); }
        inline Cplx onePole (double cutoff) { return cRecip ({ 1.0, cutoff }); }

        // shaders.cpp:78-82. The 2^min(..., 8) cap is real: without it the
        // comb's cycle count runs away at the top of the axis.
        inline double cutoffRatio (double x, double midiCutoff)
        {
            const double percent = 0.5 * (x + 1.0);
            const double midi = kShaderMinMidiNote + percent * (kShaderMaxMidiNote - kShaderMinMidiNote);
            return std::pow (2.0, juce::jmin ((midi - midiCutoff) / 12.0, 8.0));
        }

        // getYForResponse() inverted: magnitudeToDb is 8.685889638065037 * ln|H|
        // (shaders.cpp:75-77), i.e. plain 20*log10.
        inline double responseDb (Cplx response)
        {
            return 8.685889638065037
                 * std::log (juce::jmax (1.0e-9, std::sqrt (response.re * response.re
                                                          + response.im * response.im)));
        }

        // shaders.cpp:239-270. The uniforms are exactly the ones
        // FlangerResponse::loadShader sets for the *effect* (its own
        // setupFilterState hardcodes midi_cutoff 0, pass_blend 1, style 0, so
        // the two cutoffs and the two amounts come out of the comb filter's
        // setupFilter on those); for a *filter model* the caller passes the
        // filter's own values instead, which is the same shader.
        inline double combResponseDb (double x, double y, double midiCutoff,
                                      double resonance, double drive, double mix,
                                      double lowAmount, double highAmount,
                                      double cutoff1, double cutoff2)
        {
            const double kMaxCycles = 6.0;
            const double ratio = cutoffRatio (x, midiCutoff);
            const double ratioDiff = cutoffRatio (x + 0.02, midiCutoff) - ratio;
            const double maxStep = ratio >= kMaxCycles ? 1.0 : 0.0;

            const Cplx tick { resonance * std::cos (juce::MathConstants<double>::twoPi * ratio),
                              resonance * -std::sin (juce::MathConstants<double>::twoPi * ratio) };
            const Cplx lowPass = onePole (cutoffRatio (x, cutoff1));
            const Cplx highPass { 1.0 - lowPass.re, -lowPass.im };
            const Cplx onePoleResp { lowAmount * lowPass.re + highAmount * highPass.re,
                                     lowAmount * lowPass.im + highAmount * highPass.im };
            const Cplx hp2Stage = onePole (cutoffRatio (x, cutoff2));
            const Cplx hp2 { 1.0 - hp2Stage.re, -hp2Stage.im };

            Cplx filterInput { 1.0 - 0.5 * std::abs (resonance), 0.0 };
            filterInput = cMul (cMul (filterInput, onePoleResp), hp2);

            const Cplx tickThrough = cMul (cMul (tick, onePoleResp), hp2);
            Cplx denominator { 1.0 - tickThrough.re, -tickThrough.im };

            const Cplx opTimesHp2 = cMul (onePoleResp, hp2);
            const double roundValue = opTimesHp2.re * std::abs (resonance);
            const Cplx roundUp { 1.0 - roundValue, 0.0 };
            const Cplx roundDown { 1.0 + roundValue, 0.0 };

            const double maxStepMult = 1.0 - y;
            const Cplx maxStepDenominator { maxStepMult * roundUp.re + (1.0 - maxStepMult) * roundDown.re,
                                            0.0 };
            denominator.re = maxStep * maxStepDenominator.re + (1.0 - maxStep) * denominator.re;
            denominator.im = maxStep * maxStepDenominator.im + (1.0 - maxStep) * denominator.im;

            const double denominatorLength = std::sqrt (denominator.re * denominator.re
                                                      + denominator.im * denominator.im);
            const double roundStep = 1.0 - juce::jmax (maxStep, ratioDiff <= denominatorLength ? 1.0 : 0.0);
            denominator.re = roundStep * roundUp.re + (1.0 - roundStep) * denominator.re;
            denominator.im = roundStep * roundUp.im + (1.0 - roundStep) * denominator.im;

            Cplx response = cDiv ({ drive * filterInput.re, drive * filterInput.im }, denominator);
            response = { mix * response.re + (1.0 - mix), mix * response.im };
            return responseDb (response);
        }

        // shaders.cpp:472-496. `db24` is the shader's name for what the CPU side
        // calls "not 12dB": vital sets it to `style != k12Db`
        // (filter_response.cpp:424, phaser_section.cpp:154), and invert_mult
        // here is the shader's own `1 - 2*db24`.
        inline double phaserResponseDb (double x, double midiCutoff, double resonance,
                                        double db24, double peak1, double peak3,
                                        double peak5, double mix)
        {
            const double g = cutoffRatio (x, midiCutoff);
            const Cplx op = onePole (g);
            const Cplx allPass { 1.0 - 2.0 * op.re, -2.0 * op.im };
            const Cplx halfPeak = cMul (allPass, allPass);
            const Cplx p1 = cMul (halfPeak, halfPeak);
            const Cplx p3 = cMul (p1, p1);
            const Cplx p5 = cMul (p3, p1);

            const Cplx chain { peak1 * p1.re + peak3 * p3.re + peak5 * p5.re,
                               peak1 * p1.im + peak3 * p3.im + peak5 * p5.im };

            const double invertMult = 1.0 - 2.0 * db24;
            Cplx feedbackChain = cMul (chain, onePole (0.05 * g));
            feedbackChain = cMul (feedbackChain, { 1.0 - onePole (20.0 * g).re, -onePole (20.0 * g).im });

            Cplx denominator { 1.0, 0.0 };
            const Cplx scaled { invertMult * resonance * feedbackChain.re,
                                invertMult * resonance * feedbackChain.im };
            denominator.re -= scaled.re;
            denominator.im -= scaled.im;

            const Cplx phaseResponse = cDiv (chain, denominator);
            Cplx response { 0.5 + 0.5 * invertMult * phaseResponse.re,
                            0.5 * invertMult * phaseResponse.im };
            response = { mix * response.re + (1.0 - mix), mix * response.im };
            return responseDb (response);
        }

        // ---- the axis the two shaders are drawn on ---------------------------
        //
        //  Combo/Phase are *filter models* (kFilterModelNames[6]/[7]) as well as
        //  effects, and a filter model feeds those same two shaders from
        //  FilterResponse::loadShader (filter_response.cpp:432-444, :528-539)
        //  rather than from the effect's own section. The uniforms differ, so
        //  they are built here from the filter's parameters instead of being
        //  baked into the shader transcriptions above.
        //
        //  The shaders are 2D only in name: `position.x` is a position along a
        //  *midi-note* axis, not a frequency fraction. getCutoffRatio turns it
        //  back into a ratio with
        //    note = kMinMidiNote + (x + 1)/2 * (kMaxMidiNote - kMinMidiNote)
        //    ratio = 2^min((note - midiCutoff)/12, 8)
        //  so x = 0 is the middle of midi 8..137 and every octave is a constant
        //  fraction of the width. Our axis is log-frequency, which is the same
        //  thing, so the two agree as soon as the note is computed the way
        //  flanger_section.cpp publishes flanger_delay_frequency:
        //    midi = 12 * log2 (hz / kMidiZeroHz)
        static constexpr double kMidiZeroHz = 8.175798915643707;

        inline double hzForMidiNote (double note)
        {
            return kMidiZeroHz * std::pow (2.0, note / 12.0);
        }

        inline double midiNoteForHz (double hz)
        {
            return 12.0 * std::log2 (juce::jmax (1.0e-6, hz) / kMidiZeroHz);
        }

        // Our plot's axis is 20Hz..20kHz and the shader's is midi 8..137, which
        // is 12.98Hz..22.35kHz - ours fits inside it, so nothing is clamped and
        // the whole width of the plot is real curve.
        inline double shaderXForHz (double hz)
        {
            return 2.0 * (midiNoteForHz (hz) - kShaderMinMidiNote)
                       / (kShaderMaxMidiNote - kShaderMinMidiNote) - 1.0;
        }

        // CombFilter::setupFilter (comb_filter.cpp:142-196) transcribed.
        //
        //  `style` is the filter's own style index and the comb reads it as
        //  *two packed fields* (comb_filter.h:42-48): feedback style is `%3`
        //  and filter style is `/3`, over 3 feedback styles. So a style in
        //  0..5 is
        //      0 Low High Comb          3 Band Spread Comb
        //      1 Low High Flange+       4 Band Spread Flange+
        //      2 Low High Flange-       5 Band Spread Flange-
        //  - which is exactly the list our own styleName() already shows for
        //  model 6, so the branches line up with the names the user picked.
        //
        //  The `/= sqrt(...)` is inside the kComb arm only. The flange arms use
        //  the raw percent as feedback, and that asymmetry is the whole
        //  difference between a comb and a flange - porting the division into
        //  both would flatten every flange preset.
        //
        //  The band-spread arm converts each cutoff to a frequency, clamps it to
        //  [1Hz, sampleRate/2.1], and converts back - and four of these numbers
        //  come out of that round trip. The sample rate is NOT the engine's:
        //  FilterResponse's constructor puts both draw-time filters on
        //  kDefaultVisualSampleRate = 200000 (filter_response.cpp:138-141), so
        //  the ceiling is 95238Hz and the clamp only bites when a band-spread
        //  transpose pushes the cutoff above midi ~137. Getting this from
        //  kDefaultSampleRate instead would have made the top of every
        //  band-spread sweep a different curve from the one vital draws.
        static constexpr double kCombVisualSampleRate = 200000.0;
        static constexpr double kCombMaxCutoffHz =
            kCombVisualSampleRate / 2.1;                          // filter_response / comb_filter.cpp:170
        static constexpr double kCombBandOctaveRange = 8.0;      // comb_filter.h:51
        static constexpr double kCombBandOctaveMin   = 0.0;      // comb_filter.h:52
        static constexpr double kCombInputScale      = 0.5;      // comb_filter.h:54
        static constexpr double kCombMaxFeedback     = 1.0;      // comb_filter.h:55
        static constexpr int    kCombNumFeedbackStyles = 3;      // comb_filter.h:26

        struct CombFilterUniforms
        {
            double midiCutoff = 60.0, resonance = 0.0, drive = 1.0, mix = 1.0;
            double lowAmount = 1.0, highAmount = 0.0;
            double cutoff1 = 60.0, cutoff2 = 12.0;
        };

        inline CombFilterUniforms combFilterUniforms (double cutoffNote, double resonancePercent,
                                                      double blend, int style, double transpose,
                                                      double mix)
        {
            const int feedbackStyle = style % kCombNumFeedbackStyles;
            const bool bandSpread   = (style / kCombNumFeedbackStyles) != 0;
            const double percent    = juce::jlimit (0.0, 1.0, resonancePercent);

            CombFilterUniforms u;
            u.midiCutoff = cutoffNote;
            u.mix = mix;

            double feedback = 0.0;
            if (feedbackStyle == 0)                  // CombFilter::kComb
            {
                feedback = juce::jmap (percent, 0.0, 1.0, -kCombMaxFeedback, kCombMaxFeedback);
                feedback /= std::sqrt (std::abs (feedback) + 1.0e-5);
                u.drive = -feedback * feedback * kCombInputScale + 1.0;
            }
            else                                     // kPositiveFlange / kNegativeFlange
            {
                feedback = juce::jmap (percent, 0.0, 1.0, 0.0, kCombMaxFeedback);
                u.drive = 1.0 / (feedback + 1.0);
            }

            // FilterResponse::loadShader clamps what it hands the shader
            // (filter_response.cpp:435); `drive` above keeps the unclamped one.
            u.resonance = juce::jlimit (-0.99, 0.99, feedback);

            if (bandSpread)
            {
                const double center = cutoffNote + transpose;
                const double range  = (blend * 0.5 * kCombBandOctaveRange + kCombBandOctaveMin) * 12.0;
                double first  = hzForMidiNote (center + range);
                double second = hzForMidiNote (juce::jmax (cutoffNote - 48.0, center - range));
                first  = juce::jlimit (1.0, kCombMaxCutoffHz, first);
                second = juce::jlimit (1.0, kCombMaxCutoffHz, second);
                u.cutoff1 = midiNoteForHz (first);
                u.cutoff2 = midiNoteForHz (second);
                u.lowAmount  = second / first + 1.0;
                u.highAmount = 0.0;
            }
            else
            {
                u.lowAmount  = juce::jlimit (0.0, 1.0, -blend + 2.0);   // getLowGain
                u.highAmount = juce::jlimit (0.0, 1.0, blend);          // getHighGain
                u.cutoff1 = cutoffNote + transpose;
                u.cutoff2 = cutoffNote - 4.0 * 12.0;
            }
            return u;
        }

        // PhaserFilter::setupFilter (phaser_filter.cpp:59-73) transcribed. Short
        // because the filter does almost nothing: kMinResonance/kMaxResonance are
        // 0 and 1 (phaser_filter.h:28-29), so resonance is the parameter itself.
        //
        //  `db24` is `style != k12Db`, and k12Db is the *first* SynthFilter::Style
        //  (synth_filter.h:56-58) - i.e. 0. Our styleName(7, ...) reads 0 as
        //  "Positive" and 1 as "Negative", and db24 0 gives the shader
        //  invert_mult = 1 - 2*0 = +1, which is the positive one. The names and
        //  the arithmetic agree.
        struct PhaserFilterUniforms
        {
            double midiCutoff = 60.0, resonance = 0.0, db24 = 0.0, mix = 1.0;
            double peak1 = 0.0, peak3 = 1.0, peak5 = 0.0;
        };

        inline PhaserFilterUniforms phaserFilterUniforms (double cutoffNote, double resonancePercent,
                                                          double blend, int style, double mix)
        {
            PhaserFilterUniforms u;
            u.midiCutoff = cutoffNote;
            u.resonance  = juce::jlimit (0.0, 1.0, resonancePercent);
            u.peak1 = juce::jlimit (0.0, 1.0, -blend + 1.0);
            u.peak5 = juce::jlimit (0.0, 1.0, blend - 1.0);
            u.peak3 = 1.0 - u.peak1 - u.peak5;
            u.db24  = style != 0 ? 1.0 : 0.0;
            u.mix   = mix;
            return u;
        }
    }

    // ---- what a filter control is worth right now ---------------------------
    //
    //  Driven, not raw, matching Vital: FilterResponse reads every one of its
    //  settings through getOutputsTotal(outputs_, slider->getValue())
    //  (filter_response.cpp:356-370), which is the modulated value, so an LFO on
    //  cutoff swings the drawn curve with it. An unmodulated control still reads
    //  as itself - drivenControlValue falls back when the modulator is inactive.
    //
    //  The one case that fallback does not cover, and the reason `gatePrefix` is
    //  an argument: a filter *section* always runs - filter_1_on only mutes its
    //  output, which is why filter_1_cutoff still reads its 60 while filter 1 is
    //  off - but a filter in the *effects chain* stops processing when its pedal
    //  is off, and vital writes the audio-rate readouts from inside that
    //  processing. So a bypassed pedal's cutoff readout is an empty buffer, and
    //  reading it as "the value" pins the drawn corner at 8Hz instead of the
    //  261Hz the knob beside it shows. Nothing is modulated while the effect is
    //  not running, so there the knob is the truth. Empty for a section.
    namespace fxview
    {
        // The frequency window every picture on this page draws in. One scale
        // for the whole band: a filter curve and a delay's pass band sitting
        // next to each other should not make the eye re-learn what "high" means.
        static constexpr double kFMin = 20.0, kFMax = 20000.0;

        // The *level* window is per picture, because the two kinds of picture on
        // this page are not the same quantity and their parameters are three
        // orders of magnitude apart.
        //
        //  A filter's magnitude is read from its pass band downwards, so it wants
        //  room under unity: -48..+24 puts 0dB a third of the way down and
        //  leaves two thirds for the stop band. That window was the only one
        //  there was, and every picture inherited it.
        //
        //  A *gain* curve - an EQ band, a reverb shelf - is read either side of
        //  unity, and its parameters are small next to that: vital's EQ gains
        //  are +/-15dB (digital_svf.h:29-30) and a reverb shelf is -6..0
        //  (synth_parameters.cpp:148-155). Drawn in the filter window, a shelf
        //  at full travel moved the curve by 6/72 = 8% of the picture, and 0dB
        //  sat at 0.343 of the height instead of the middle - measured on the
        //  installed build, 2026-10-11, and what "the values look wrong" was.
        //
        //  So the window travels with the picture. A gain picture asks for its
        //  own parameter's range and gets it centred on unity, which is the one
        //  property an EQ/reverb picture has to have: boosting and cutting the
        //  same amount have to look like the same amount.
        struct DbWindow
        {
            double top = 24.0;
            double bottom = -48.0;

            // A filter's magnitude: the window this page has always used.
            static DbWindow filterMagnitude() { return { 24.0, -48.0 }; }

            // A gain control's own range, made symmetric about unity so 0dB lands
            // on the middle line whatever the parameter happens to be. The floor
            // keeps a +/-0dB control from drawing a window with no height at all;
            // the ceiling is where a filter window starts again, and the
            // parameters that reach it (a compressor's +/-30dB) have a picture of
            // their own that does not come through here.
            static DbWindow gain (double minGain, double maxGain, double floorDb = 6.0)
            {
                const double span = juce::jlimit (floorDb, 24.0,
                                                  juce::jmax (std::abs (minGain),
                                                              std::abs (maxGain)));
                return { span, -span };
            }
        };

        inline float xForHz (juce::Rectangle<float> r, double hz)
        {
            const double t = (std::log10 (juce::jlimit (kFMin, kFMax, hz)) - std::log10 (kFMin))
                           / (std::log10 (kFMax) - std::log10 (kFMin));
            return r.getX() + r.getWidth() * (float) t;
        }

        //  The inverse of xForHz, and the note that a frequency is worth: what a
        //  drag across a logarithmic axis needs. A gesture that moves a
        //  parameter by a fraction of its *range* per pixel is only "跟手" when
        //  the axis is drawn linearly in that parameter - here it is drawn in
        //  log frequency, so the fraction version gains 7% (measured: 64.2px of
        //  handle travel for a 60px drag) and the difference is visible in a
        //  long drag. Going out through the same map and back keeps the two
        //  ends of the gesture on top of each other whatever the axis is.
        inline double hzForX (juce::Rectangle<float> r, float x)
        {
            const double t = juce::jlimit (0.0, 1.0,
                                           (double) (x - r.getX()) / (double) juce::jmax (1.0f, r.getWidth()));
            return kFMin * std::pow (kFMax / kFMin, t);
        }

        inline float yForDb (juce::Rectangle<float> r, double db, DbWindow window)
        {
            const double t = (window.top - juce::jlimit (window.bottom, window.top, db))
                           / (window.top - window.bottom);
            return r.getY() + r.getHeight() * (float) t;
        }

        //  ---- the signal behind a frequency picture --------------------------
        //
        //  A faint FFT of what is actually playing, drawn behind a response
        //  curve so the shape and the sound are read together. Born on the EQ
        //  (2026-11-18, erra: "背图有个 fft 这样可以同时看信号"), moved here when
        //  the F.FX pedal asked for the same picture - one implementation and
        //  not two, because the last time a spectrum formula was written twice
        //  it cost a whole octave (see the 48k note in update()).
        //
        //  Callers own the questions this class cannot answer: which buffer to
        //  read (there is one, the master bus, and it is at the *end* of the
        //  chain), how big the picture has to be to be worth a transform, and
        //  what colour the pedal's accent is.
        class SpectrumScope
        {
        public:
            static constexpr int   kFftBits  = 13;          // 8192 points
            static constexpr int   kFftSize  = 1 << kFftBits;
            static constexpr int   kCols     = 256;
            static constexpr float kFloorDb  = -78.0f;
            static constexpr float kTopDb    =   6.0f;
            static constexpr float kDeadBand = 1.0f / 512.0f;

            //  Below this the picture is a pedal card's 83px copy: an FFT would
            //  be spent on a placemat. It is also the width below which the EQ
            //  stops naming its decades - one number for "this is the small
            //  copy", used by whoever is drawing.
            static constexpr float kMinWidth = 200.0f;

            //  Returns true when the picture changed and the caller owes a
            //  repaint. `live` is the caller's "on screen and big enough".
            bool update (ErraSynthAudioProcessor& proc, bool live, const char* traceTag)
            {
                if (! live)
                    return reset();

                //  ⚠ 48k here, 96k for the equaliser module's own buffer, and
                //  the difference is a whole octave. The oversampling factor
                //  multiplies every *module's* rate (framework/processor.h:160-168),
                //  and the master bus is not one of those: output_total_ brings
                //  the domain back down before writeAudio copies straight out of
                //  engine_->output(0). Measured, not assumed - labelling this
                //  buffer with the module rate doubled every bin's frequency and
                //  drew a saw's 220Hz fundamental at 440Hz.
                const auto* memory = proc.engine().getAudioMemory();
                const int   fs     = proc.engine().getSampleRate();

                if (memory == nullptr || fs < 1000)
                    return false;

                if ((int) fft_.size() < 2 * kFftSize)
                    fft_.assign ((size_t) (2 * kFftSize), 0.0f);
                std::fill (fft_.begin(), fft_.end(), 0.0f);

                //  The newest window, left channel. Stereo would double the cost
                //  to draw one bar graph: the two land within a pixel of each
                //  other on a mono-ish patch, and on a wide one the left is the
                //  channel nothing downstream cancels.
                memory->readSamples (fft_.data(), kFftSize, 0, 0);

                for (int i = 0; i < kFftSize; ++i)
                    fft_[(size_t) i] *= 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi
                                                               * (float) i / (float) (kFftSize - 1));

                //  ⚠ 13 and not 11. vital::FFT<bits> hands out one static
                //  transform per order, and WaveFrame is FFT<11> on the engine's
                //  side; sharing that instance with this 30Hz poll is a data
                //  race inside juce::dsp::FFT. Nothing else in this tree
                //  instantiates 13. Two SpectrumScopes can use it, because their
                //  callers' `live` flags are never true at the same time - the
                //  FX page opens one pedal drawer at a time.
                vital::FFT<kFftBits>::transform()->transformRealForward (fft_.data());

                const auto* bins  = reinterpret_cast<const std::complex<float>*> (fft_.data());
                const int   last  = kFftSize / 2 - 1;

                //  4/N, not 2/N: the real transform gives N/2 bins for a single
                //  sided spectrum, and Hann throws away half the energy again.
                //  With both folded in a full-scale sine reads 0dBFS.
                const float scale = 4.0f / (float) kFftSize;

                bool changed = false;

                for (int b = 0; b < kCols; ++b)
                {
                    //  Each column owns a slice of the log axis and takes the
                    //  loudest bin in it: a peak that fell between two columns is
                    //  the thing a spectrum is read for, so averaging would hide
                    //  it. At 256 columns a column is narrower than a harmonic at
                    //  1kHz, which is the reason for the count.
                    const double t0  = (double) b / (double) kCols;
                    const double t1  = (double) (b + 1) / (double) kCols;
                    const double hz0 = kFMin * std::pow (kFMax / kFMin, t0);
                    const double hz1 = kFMin * std::pow (kFMax / kFMin, t1);

                    int i0 = (int) std::floor (hz0 * (double) kFftSize / (double) fs);
                    int i1 = (int) std::ceil  (hz1 * (double) kFftSize / (double) fs);

                    i0 = juce::jlimit (1, last, i0);      // bin 0 is DC, not a frequency
                    i1 = juce::jlimit (i0, last, i1);

                    float peak = 0.0f;
                    for (int i = i0; i <= i1; ++i)
                        peak = juce::jmax (peak, std::abs (bins[i]));

                    const float db = 20.0f * std::log10 (peak * scale + 1.0e-9f);
                    const float target = juce::jlimit (0.0f, 1.0f,
                                                       (db - kFloorDb) / (kTopDb - kFloorDb));

                    //  Both ends eased towards the reading. The first version was
                    //  `target > was ? target : was * 0.72f`: rise instantly,
                    //  then on the way down ignore the target and multiply by a
                    //  constant. At 30Hz that constant is -2.8dB a frame, so a
                    //  column only had to wobble a couple of dB in the transform
                    //  to be shoved to the top on one frame and dropped most of
                    //  the way back on the next - the 30Hz flicker erra saw on a
                    //  note that was not changing at all. Falling *towards* the
                    //  new reading is the difference between a meter and a
                    //  flickering bar; 0.15 a frame is a ~190ms release, the same
                    //  shape AnalysisSpectrumView uses. Rising keeps most of its
                    //  speed (0.55 a frame reaches a transient in ~60ms) because
                    //  a peak that arrives is a fact, not noise.
                    float& was = shown_[(size_t) b];
                    const float now = was + (target - was) * (target > was ? 0.55f : 0.15f);

                    //  Snap at a thousandth rather than trailing it forever: a
                    //  column that is not visible must not keep the repaint alive.
                    const float next = now < kDeadBand ? 0.0f : now;

                    changed = changed || std::abs (next - was) > 1.0e-4f;
                    was = next;
                }

                lit_ = ! std::all_of (shown_.begin(), shown_.end(),
                                      [] (float v) { return v <= 0.0f; });

                if (traceTag != nullptr && moddrag::traceEnabled())
                {
                    int best = 0;
                    for (int b = 1; b < kCols; ++b)
                        if (shown_[(size_t) b] > shown_[(size_t) best])
                            best = b;

                    const double peakHz = kFMin * std::pow (kFMax / kFMin,
                                                            ((double) best + 0.5) / (double) kCols);

                    moddrag::trace (juce::String (traceTag)
                                    + "  fs " + juce::String (fs)
                                    + "  peakbar " + juce::String (best)
                                    + "  hz " + juce::String (peakHz, 0)
                                    + "  v " + juce::String (shown_[(size_t) best], 3));
                }

                return changed || lit_;
            }

            void draw (juce::Graphics& g, juce::Rectangle<float> r, float base,
                       juce::Colour accent) const
            {
                if (! lit_)
                    return;

                const float pitch = r.getWidth() / (float) kCols;
                const float tall  = base - r.getY();
                const float x0    = r.getX() + 0.5f * pitch;
                const float x1    = r.getX() + ((float) (kCols - 1) + 0.5f) * pitch;

                juce::Path edge;
                for (int b = 0; b < kCols; ++b)
                {
                    const float x = r.getX() + ((float) b + 0.5f) * pitch;
                    const float y = base - shown_[(size_t) b] * tall;

                    if (b == 0)
                        edge.startNewSubPath (x, y);
                    else
                        edge.lineTo (x, y);
                }

                //  The outline, then the same line closed along the floor: the
                //  fill is an area under the spectrum, not a stroke over it.
                auto shape = edge;
                shape.lineTo (x1, base);
                shape.lineTo (x0, base);
                shape.closeSubPath();

                g.saveState();
                g.reduceClipRegion (r.toNearestInt());

                g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.26f),
                                                         r.getCentreX(), r.getY(),
                                                         accent.withAlpha (0.02f),
                                                         r.getCentreX(), base,
                                                         false));
                g.fillPath (shape);

                //  The top edge on its own, because a level read off a fade is a
                //  guess: the gradient says "energy is somewhere here", the line
                //  says where.
                g.setColour (accent.withAlpha (0.42f));
                g.strokePath (edge, juce::PathStrokeType (1.0f));

                g.restoreState();
            }

            bool lit() const { return lit_; }

        private:
            //  Puts the bars out rather than freezing a spectrum from a moment
            //  ago - a closed drawer, or the card's small copy.
            bool reset()
            {
                if (! lit_)
                    return false;

                std::fill (shown_.begin(), shown_.end(), 0.0f);
                lit_ = false;
                return true;
            }

            std::vector<float> fft_;                                    // scratch, 2*kFftSize
            std::vector<float> shown_ = std::vector<float> ((size_t) kCols, 0.0f);
            bool lit_ = false;                                          // any column above zero
        };

        inline bool running (ErraSynthAudioProcessor& proc, const std::string& gatePrefix)
        {
            return gatePrefix.empty()
                || engineRawValue (proc, gatePrefix + "on") >= 0.5f;
        }

        //  The word that says a picture is switched out - one helper rather than
        //  ten, because the font used to be *inherited* and inheritance here was
        //  the bug:
        //
        //    EngineView::paint only sets a font inside its caption branch. The
        //    card's copy of a picture has its caption turned off (at 89px a
        //    caption is an ellipsis over the curve), so for six of the views the
        //    word was drawn in whatever the Graphics happened to default to -
        //    about 15px - while the detail band's copy, whose caption is on, drew
        //    it at 9. The compressor's view set 9px itself and was therefore the
        //    odd one out *on the strip*; the frequency shifter, the flanger and
        //    the phaser drew no word at all. Four sizes and a missing word, all
        //    from one unset font.
        //
        //  Setting colour and font here makes the word independent of what ran
        //  before it, and every view that can be switched off calls it.
        //
        //  Sized from the box because the box is two sizes: 89x84 on the card and
        //  up to 988x98 in the detail band. The word is six capitals, so its
        //  width is the term that leads; the height is the ceiling for a box that
        //  is wide but short.
        //
        //  ⚠ Pass the *whole* plotting rectangle. The size is derived from the
        //  box, so a box that has already been through removeFrom* is smaller
        //  than it reads: SHIFT's 89x84 card is 11px wide by the time its 78px
        //  readout column has been taken off, and a word in an 11px box spills
        //  over the readout instead of reading as a word. That was a real
        //  regression; the copy it needs is kept in FxShiftView::drawPlot.
        inline void drawBypassed (juce::Graphics& g, juce::Rectangle<float> r)
        {
            //  Across the middle, not a chip in the corner.
            //
            //  A corner badge was tried on 2026-10-17 (87e99b8), on the argument
            //  that ten pedals switched off read as ten watermarks. erra's call
            //  is the other way: the state belongs where the eye already is -
            //  on the picture - and what made the old version heavy was the
            //  word, not the position. BYPASSED was eight capitals in an 84px
            //  box; BYPASS is six at the same size, and the drawing shows
            //  through around it.
            const float size = juce::jlimit (9.0f, 15.0f,
                                             juce::jmin (r.getWidth()  * 0.125f,
                                                         r.getHeight() * 0.20f));

            //  The size above is asked for by the box, not by the interface's
            //  type scale, so the family correction does not apply: undone here,
            //  the word stays the size this box was measured for in any family
            //  (uifont::font multiplies every height it is handed). Left scaled,
            //  MiSans grew it 19% and it stopped matching the plots it sits on.
            const auto label = osui::uifont::font (size / osui::uifont::currentScale(), true);

            //  Six bold capitals run about 3.8 sizes wide. A rect narrower than
            //  that gets nothing rather than a word with its ends outside it -
            //  SHIFT's plot is the case, and drawText does not shrink.
            if (r.getWidth() < size * 3.8f)
                return;

            g.setColour (osui::kOffText.withAlpha (0.60f));
            g.setFont (label);
            g.drawText ("BYPASS", r, juce::Justification::centred, false);
        }

        inline float liveValue (ErraSynthAudioProcessor& proc, const std::string& gatePrefix,
                                const std::string& name)
        {
            const float raw = engineRawValue (proc, name);
            return running (proc, gatePrefix) ? engineDrivenValue (proc, name, raw) : raw;
        }

        // Cutoff is a MIDI note number (8..136), which is how the engine hands
        // it to the filters - vital's utils::midiNoteToFrequency, kMidi0Frequency
        // * 2 ^ (note / 12), written out here rather than included so a view
        // depends on the parameter and not on the framework header.
        //  A midi note as the frequency the picture is drawn against. Split out
        //  of hzForNote below because a handle has to be placed from the note
        //  the *parameter* holds, while the curve is drawn from the driven one.
        inline float hzForNoteValue (float note)
        {
            return 8.175798915643707f * std::pow (2.0f, juce::jlimit (0.0f, 136.0f, note) / 12.0f);
        }

        //  ...and the way back, so a drag can be described in the parameter's
        //  own units after being read off the picture's.
        inline float noteForHz (double hz)
        {
            return (float) juce::jlimit (0.0, 136.0,
                                         12.0 * std::log2 (juce::jlimit (8.175798915643707, 20530.0, hz)
                                                           / 8.175798915643707));
        }

        inline float hzForNote (ErraSynthAudioProcessor& proc, const std::string& gatePrefix,
                                const std::string& name)
        {
            return hzForNoteValue (liveValue (proc, gatePrefix, name));
        }

        inline juce::String hzText (float hz)
        {
            if (hz >= 1000.0f)
                return juce::String (hz / 1000.0f, 2) + " kHz";
            return juce::String (hz, 0) + " Hz";
        }

        // A status output - one of the audio-rate readouts vital creates with
        // createStatusOutput (sound_engine.cpp:104-108), which are not
        // parameters and so are not in the controls map engineRawValue reads.
        // `flanger_delay_frequency` (Hz) and `phaser_cutoff` (already a midi
        // note) are the two this page needs; both are per-channel, and channel
        // 0 is the left one. Zero when the effect has not published yet.
        inline float statusValue (ErraSynthAudioProcessor& proc, const std::string& name)
        {
            const auto* out = proc.engine().getEngine()->getStatusOutput (name);
            return out != nullptr ? out->value()[0] : 0.0f;
        }

        // The vertical window the comb and the phaser are drawn in.
        //
        // It used to be the shader's own -30..+20 dB (shaders.cpp:51-52), on
        // the argument that those two curves are that shader's formula
        // transcribed, and that drawing them on the page's window instead would
        // silently rescale the thing being transcribed. That argument holds for
        // the *response* and not for the *axis*: -30..+20 is the range the
        // shader maps to colour across a whole spectrum, and in it 0 dB sits a
        // third of the way down. A single curve drawn there uses the top half
        // and leaves the bottom half empty, because a comb never travels far
        // below unity - measured on the shipped build across
        // flanger_feedback 0.50..0.99, the trough stays at -4.7..-5.6 dB and
        // only the peaks move (from +3.9 dB at 0.50 to past +20 dB at 0.95).
        //
        // So the drawn window is the one those numbers ask for: the trough just
        // inside the bottom edge, the peaks the room they use, and 0 dB at 0.83
        // of the height instead of 0.40. filterdraw::kShaderMinDb /
        // kShaderMaxDb stay what the shader says they are; these two are what
        // the picture is read against.
        static constexpr double kPlotMinDb = -6.0;
        static constexpr double kPlotMaxDb = 30.0;

        inline float yForShaderDb (juce::Rectangle<float> r, double db)
        {
            const double t = (kPlotMaxDb
                              - juce::jlimit (kPlotMinDb, kPlotMaxDb, db))
                           / (kPlotMaxDb - kPlotMinDb);
            return r.getY() + r.getHeight() * (float) t;
        }

        // The lines that window is read against: 0 dB, and its two ends.
        inline void drawShaderGrid (juce::Graphics& g, juce::Rectangle<float> r)
        {
            g.setColour (osui::kBody.withAlpha (0.35f));
            g.drawHorizontalLine ((int) yForShaderDb (r, 0.0), r.getX(), r.getRight());
            g.setColour (osui::kBody.withAlpha (0.16f));
            g.drawHorizontalLine ((int) yForShaderDb (r, kPlotMinDb),
                                  r.getX(), r.getRight());
            g.drawHorizontalLine ((int) yForShaderDb (r, kPlotMaxDb),
                                  r.getX(), r.getRight());
        }

        // ---- the plate under a list that lives on a picture ------------------
        //
        //  The first version of these chips (2026-11-17) was drawn in the
        //  interface's *neutral* ink: `kBody` at 6% for the fill, 20% for the
        //  edge, `kOffText` at 82% for the word. Three greys, none of them above
        //  a fifth of an alpha, on a plate that is already pale - measured on
        //  the installed build the chip's whole rectangle was 3 to 5 levels away
        //  from the background it sat on, which is a control nobody sees.
        //
        //  The fix is not "more ink", it is *the right ink*. Every other control
        //  that belongs to a pedal is drawn in that pedal's accent (the order
        //  switch's lit segment, the handles, the curves), so a chip in grey
        //  reads as an annotation on the drawing rather than as a control in it.
        //  Accent fill + accent edge puts it in the same family, and the word at
        //  full strength (kBodyText, not kOffText - which is the *disabled*
        //  label colour) makes it readable at 8 screen pixels.
        //
        //  Size: `labelFont` snaps 9.5 down to the 9.0 tier, so the old chips
        //  were drawing 7px tall on a 0.75 scaled window. 11.0 snaps *up* to
        //  11.5 - the title tier - which is the smallest size that stops being
        //  texture. A chip is a title for its parameter, not small print.
        inline constexpr float kChipFont = 11.0f;

        inline void drawChipPlate (juce::Graphics& g, juce::Rectangle<float> box,
                                   juce::Colour accent, bool live, bool hot)
        {
            if (! live)
                return;                     // a reading is not a control

            g.setColour (accent.withAlpha (hot ? 0.22f : 0.11f));
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (accent.withAlpha (hot ? 0.90f : 0.46f));
            g.drawRoundedRectangle (box.reduced (0.5f), 2.5f, 1.0f);
        }

        // The caret is the only thing that says "this word opens a list". The
        // arrows beside it promise a step, which is also a way to the sixth
        // model but not a way to *see* it.
        inline void drawChipCaret (juce::Graphics& g, float x, float centreY,
                                   juce::Colour accent, bool hot)
        {
            juce::Path caret;
            caret.addTriangle (x, centreY - 2.0f, x + 5.0f, centreY - 2.0f,
                               x + 2.5f, centreY + 2.5f);
            g.setColour (accent.withAlpha (hot ? 0.95f : 0.62f));
            g.fillPath (caret);
        }

        // ---- the dot a picture puts on its own values ------------------------
        //
        //  A picture that can be pulled has to say so before the hand arrives.
        //  The cursor only changes once the pointer is already on the dot, and
        //  on a page of ten curves a draggable one and a readout one look
        //  identical until then - which is most of why the dragging was
        //  invisible on this page.
        //
        //  One drawing for all of them, because the gesture is one gesture. A
        //  white core first, so the dot reads on top of its own curve whatever
        //  the accent is; the ring then says whether the hand is on it.
        inline void drawHandle (juce::Graphics& g, juce::Point<float> at,
                                juce::Colour accent, bool hovered)
        {
            const float r = hovered ? 5.5f : 4.0f;

            g.setColour (accent.withAlpha (hovered ? 0.20f : 0.10f));
            g.fillEllipse (at.x - r - 3.0f, at.y - r - 3.0f,
                           (r + 3.0f) * 2.0f, (r + 3.0f) * 2.0f);

            g.setColour (juce::Colours::white.withAlpha (hovered ? 0.95f : 0.78f));
            g.fillEllipse (at.x - r, at.y - r, r * 2.0f, r * 2.0f);

            g.setColour (accent.withAlpha (hovered ? 1.0f : 0.80f));
            g.drawEllipse (at.x - r, at.y - r, r * 2.0f, r * 2.0f, hovered ? 1.8f : 1.3f);
        }

        // Where a parameter sits across or up a plot, 0..1. Clamped, because a
        // parameter can be parked outside the window a picture draws - a cutoff
        // below the plot's floor - and a dot outside the frame is a dot nobody
        // can catch.
        inline float normOf (ErraSynthAudioProcessor& proc, const std::string& name)
        {
            if (const auto* d = detailsFor (name))
                if (d->max > d->min)
                    return juce::jlimit (0.0f, 1.0f,
                                         (engineRawValue (proc, name) - d->min)
                                             / (d->max - d->min));
            return 0.0f;
        }

        // How much travel one parameter's whole range is worth. Zero when the
        // parameter is not in the details table - the nudge below then does
        // nothing, rather than dividing by a range this file would have had to
        // invent.
        inline float rangeOf (const std::string& name)
        {
            if (const auto* d = detailsFor (name))
                return d->max - d->min;
            return 0.0f;
        }

        // One parameter moved by an amount, clamped to what it can hold. False
        // when nothing changed - either the parameter is unknown or the value
        // was already against the end the drag pushed it towards, and neither
        // deserves a repaint or a line in the trace.
        inline bool nudge (ErraSynthAudioProcessor& proc, const std::string& name, float amount)
        {
            const auto* d = detailsFor (name);
            if (d == nullptr || amount == 0.0f)
                return false;

            const float before = engineRawValue (proc, name);
            const float next = juce::jlimit (d->min, d->max, before + amount);
            if (std::abs (next - before) < 1.0e-4f)
                return false;

            proc.setControlValue (name, (vital::mono_float) next);
            return true;
        }
    }

    // ---- a picture you can also pull ----------------------------------------
    //
    //  Vital's filter pictures are all read-and-dragged the same way
    //  (distortion_section.h:46-54, delay_section.h:137-141): the pointer's
    //  travel across the full width is the first parameter's whole range, its
    //  travel down the full height the second's, and a diagonal drag moves both
    //  at once. More than one picture here does that, so it lives once.
    namespace fxdrag
    {
        //  `Axes` is declared up beside EngineView, which describes its handles
        //  in these terms - see the note there.

        // The gesture, as a member of whichever picture has one. Interception
        // *is* the state - EngineView starts with mouse clicks off - so turning
        // the gesture on is turning them on, and there is no second flag that
        // could come to disagree with what the component actually does.
        class Pull
        {
        public:
            void setEditable (EngineView& host, bool on,
                              const juce::String& whenOn, const juce::String& whenOff)
            {
                if (on == editable_)
                    return;
                editable_ = on;
                host.setInterceptsMouseClicks (on, false);
                host.setMouseCursor (on ? juce::MouseCursor::UpDownLeftRightResizeCursor
                                        : juce::MouseCursor::NormalCursor);
                // The tooltip travels with the capability, so the promise and
                // the gesture cannot come apart: a curve that cannot be dragged
                // must not say that it can.
                host.setTooltip (on ? whenOn : whenOff);
            }

            bool on() const noexcept { return editable_; }

            void begin (const juce::MouseEvent& e) { last_ = e.getPosition(); }

            // The travel this event added, or false when the gesture is off, the
            // button is not the left one, or the pointer has not actually moved.
            // Left button only because JUCE reports a drag of *any* button here
            // and on this page the other one is spoken for: every cell in the
            // grid beside these pictures opens its modulation menu on a right
            // click, and a right drag that quietly moved a cutoff would be that
            // gesture doing something else.
            bool travel (const juce::MouseEvent& e, juce::Point<int>& delta)
            {
                if (! editable_ || ! e.mods.isLeftButtonDown())
                    return false;

                const juce::Point<int> pos = e.getPosition();
                delta = pos - last_;
                last_ = pos;
                return ! delta.isOrigin();
            }

        private:
            bool editable_ = false;
            juce::Point<int> last_;
        };

        // One parameter moved by what that travel is worth - the same
        // read-modify-write a knob does, so the control, the picture and
        // anything else reading the parameter all see one number. `plot` is the
        // rectangle the hand is on, and its two edges are the ends of the
        // travel.
        //
        // A picture may have only one axis: the distortion's transfer curve
        // reads its input along the plot and its output up it, so neither is a
        // parameter and the only thing there is to pull is the drive. Naming
        // one axis and leaving the other empty is how that is said - `nudge`
        // would refuse an empty name anyway, but only by falling through a
        // lookup that is not meant to be asked, which is a thinner guarantee
        // than a check.
        inline bool apply (const Axes& ax, juce::Point<int> delta,
                           juce::Rectangle<float> plot, ErraSynthAudioProcessor& proc)
        {
            const float w = juce::jmax (1.0f, plot.getWidth());
            const float h = juce::jmax (1.0f, plot.getHeight());

            bool moved = false;
            if (! ax.across.empty())
                moved = fxview::nudge (proc, ax.across,
                                       (float) delta.x * fxview::rangeOf (ax.across) / w);
            if (! ax.down.empty())
                moved = fxview::nudge (proc, ax.down,
                                       -(float) delta.y * fxview::rangeOf (ax.down) / h) || moved;
            return moved;
        }
    }

    class FilterResponseView : public EngineView
    {
    public:
        FilterResponseView (ErraSynthAudioProcessor& p, int filterNumber)
            : EngineView (p, kAccentFilter),
              prefix_ ("filter_" + std::to_string (filterNumber) + "_"),
              otherPrefix_ ("filter_" + std::to_string (filterNumber == 1 ? 2 : 1) + "_"),
              bar_ (kAccentFilter.base)
        {
            setTooltip ("Which way the filter points, from its own settings");

            // The `< Analog : 24dB >` strip: the same selector vital puts on
            // its filter title line. The arrows step model and style in one
            // motion, the way vital's do; the name opens the full list behind
            // them, which is the part stepping cannot reach - Analog to Comb is
            // five styles of travel when what you have in mind is Comb.
            bar_.onPrev = [this] { step (-1); };
            bar_.onNext = [this] { step (1); };
            bar_.onBrowse = [this] { chooseModel(); };
            // The bar is the shared `< name >` strip; its default tooltips say
            // "wavetable", which is wrong on a filter's.
            bar_.setZoneTooltips ("Previous filter model", "Filter model list",
                                  "Next filter model");

            //  The name in the pedal's accent, sized to the word, with no plate
            //  behind it - what erra settled on after two attempts. See
            //  WavetableBar::setNameChip. Without it the stock pill stretches to
            //  the 380px the caller offers and the title line reads as a text
            //  field on the graph.
            bar_.setNameChip (true);
            addAndMakeVisible (bar_);
            setInterceptsMouseClicks (false, true);
            topInset_ = kBarH + 2;

            syncFromEngine();
        }

        // The FX page's F.FX pedal wants the same curve on different terms: the
        // effect is filter_fx_, its own filter rather than one of the pair the
        // OSC column merges, and its model and style are two of the knobs in
        // the grid beside the curve. So there is no second curve to compare
        // against, and the selector strip would be a second copy of a choice
        // the grid already offers. Both are subtracted here - what is left is
        // the picture - and the prefix is an argument rather than a convention,
        // so a suffix other than filter_N_ is something this view was built for
        // rather than something it has to be talked into.
        //
        // `gatePrefix_` is also set here, and it is the one thing this build
        // needs that the merged column does not: a filter *section* runs whether
        // or not it is switched on - filter_1_on only mutes its output, which is
        // why filter_1_cutoff still reads its 60 while filter 1 is off - but a
        // filter in the *effects chain* stops processing when its pedal is off,
        // and vital writes the audio-rate readouts from inside that processing.
        // So a bypassed pedal's cutoff readout is an empty buffer, and reading
        // it as "the value" would pin the drawn corner at 8Hz instead of the
        // 261Hz the knob says. Nothing is modulated while the effect is not
        // running, so the control's own value is the truth here and the driven
        // one is the truth there. See fxview::liveValue.
        // `secondParam` is the **suffix** the vertical axis is read from and
        // written to - `"resonance"` under `"filter_fx_"`. A full parameter name
        // here composes one the engine has never heard of, which reads back as a
        // constant and takes no writes.
        FilterResponseView (ErraSynthAudioProcessor& p, const std::string& soloPrefix,
                            const std::string& secondParam = "resonance",
                            bool withSpectrum = false)
            : EngineView (p, kAccentFilter),
              prefix_ (soloPrefix),
              otherPrefix_ (soloPrefix),
              gatePrefix_ (soloPrefix),
              secondParam_ (secondParam),
              bar_ (kAccentFilter.base),
              spectrumOn_ (withSpectrum)
        {
            setIdleTip ("The shape this filter makes, from its own settings");
            otherOnScreen_ = false;       // no pair behind it
            setCaptionVisible (false);    // the band's own plate names the pedal

            //  The `< Analog : 24dB >` strip, on the FX pedal as well.
            //
            //  The merged column hands this strip up to the section that owns
            //  it (handOffNameBar) because the column has an empty row to put
            //  it on. The pedal has no such row - the band is 131px and every
            //  pixel of it is the picture - so the strip is a row *of* the
            //  picture, taken off its top the way the distortion's head row is.
            //
            //  It is worth those 19px because model and style are the two
            //  parameters that decide what the curve *is*: eight models, ten
            //  styles, and the shape changes when either moves. Two dropdowns
            //  in the grid beside the picture could say "Formant" while the
            //  picture showed something else and nobody would notice. On the
            //  strip the name is on the curve's own title line, the way vital
            //  draws it.
            //  ★ No strip on this pedal at all (erra, 2026-11-17).
            //
            //  The model line went through four shapes in one afternoon - the
            //  stock 380px pill, a pill that hugged the word, bare text, then
            //  accent text - and the answer was none of them: on a pedal whose
            //  *whole face* is a frequency response, a title line above it is
            //  one more row spent saying what the curve already says. It goes,
            //  and the curve gets its 19px back (topInset_ = 0, so resized()
            //  lays no bar at all).
            //
            //  Model and style are not lost: they return to the drawer, where
            //  they were before the strip existed, as two list cells
            //  (PanelLayouts::filterFxLayout). That is the better home for them
            //  anyway - a drawer is closed until asked for, while the strip was
            //  always on screen taking a row from the picture.
            bar_.setVisible (false);
            topInset_ = 0;
            barMaxW_ = 0;

            syncFromEngine();
        }

        // ---- the curve is something you pull --------------------------------
        //
        // Vital's own arithmetic, from its distortion filter picture
        // (interface/editor_sections/distortion_section.h:46-54): the pointer's
        // travel across the full width is the first parameter's whole range, its
        // travel down the full height the second's, and a diagonal drag moves
        // both at once. The ranges are read off the parameters rather than
        // written down here - filter_fx_cutoff is a MIDI note (8..136) and its
        // resonance is 0..1, and neither number belongs in drawing code. The
        // arithmetic itself is fxdrag::apply, next to the other picture that
        // uses it.
        //
        // Off by default. The merged FILTER column edits through its controls
        // and uses the curve to read them back, so a gesture there would be a
        // second way to do what the knobs already do; the FX band is the home
        // where the shape *is* the thing being tuned.
        void setEditable (bool on) override
        {
            EngineView::setEditable (on);
            //  "Both at once" is what the gesture now does, so the tooltip says
            //  it, and shift is worth a word: it is the only way to say "one
            //  axis" on a picture that no longer locks by itself.
            setIdleTip (on ? "Filter shape - drag to move the cutoff and the "
                             + secondParam_ + " together, shift holds it to one axis,"
                             " wheel for fine " + secondParam_
                           : "The shape this filter makes, from its own settings");
        }

        //  One handle and no second landmark, so a press that misses it should
        //  still start the gesture: the alternative is a picture that looks
        //  editable over its whole width and answers a press on 1.2% of it.
        bool grabsAnywhere() const override { return true; }

        //  ★ Both axes, always (erra, 2026-11-18). The base class locks a
        //  press-anywhere picture to whichever axis the hand moved first, and on
        //  this pedal that read as a broken gesture: a 44px diagonal came back
        //  as eight `dx 0` lines with the cutoff untouched at 60.00 while the
        //  resonance ran 0.35 to 0.83. The corner and the resonance are two
        //  numbers, and the hand that wants both should not have to let go and
        //  press again to get the second one.
        //
        //  This is also what the EQ's three bands already do - they are free on
        //  both axes - so the FX page now reads the same way whichever picture
        //  the hand is on.
        bool locksAxis() const override { return false; }

        //  ...and shift puts the lock back for the duration of the gesture, for
        //  the sweep that must not touch the resonance at all. The direction is
        //  decided by the hand's first 3px, exactly as the always-locked pictures
        //  do it.
        bool shiftLocksAxis() const override { return true; }

        //  12px of vertical travel before the resonance moves at all (erra,
        //  2026-11-18). Measured on this picture: a 120px sweep with 7px of sag
        //  moved the resonance 0.35 -> 0.286, which is 6% of its range from a
        //  gesture that had no vertical intent. The dead band is spent rather
        //  than dropped (see axisTravel), so a deliberate upward pull still moves
        //  as soon as it clears 12px, and from there it is one pixel for one.
        //
        //  Horizontal has no dead band: the cutoff's axis is fine - a note is
        //  ~0.06 of the width - so there is no drift worth defending against, and
        //  a 12px delay on the axis the hand mostly uses would read as lag.
        int axisDeadband (bool vertical) const override { return vertical ? 12 : 0; }

        //  The wheel, for the axis the picture cannot give a pixel per pixel.
        //  Resonance moves the peak's height, and the peak has about 22px of a
        //  125px plot to move in, so a vertical drag is coarse by construction -
        //  measured: a 40px drag asked for more than the axis could give and
        //  pinned the parameter at 1.0 after 10px of visible movement. A notch
        //  is 2% of the range, so twenty notches cover it: fine enough to place
        //  a peak, coarse enough to cross the range without a sore wrist.
        bool wheelGrab (int h, int steps) override
        {
            if (h < 0 || h >= (int) grabs().size() || secondParam_.empty())
                return false;

            return fxview::nudge (proc_, prefix_ + secondParam_, 0.02f * (float) steps);
        }

        juce::String handleTip (int) override
        {
            return secondParam_ == "resonance" ? "wheel: resonance" : juce::String();
        }

        //  One dot, at the corner: `prefix_ + "cutoff"` across and
        //  `prefix_ + secondParam_` up. `secondParam_`, not the word "resonance":
        //  the same picture is what a delay's filter draws, where the vertical
        //  axis is the pass band's width, and only the parameter name differs.
        void rebuildGrabs() override
        {
            if (! editable() || plot_.getWidth() < 8.0f)
            {
                setGrabs ({});
                return;
            }

            const std::string across = prefix_ + "cutoff";
            const std::string down = prefix_ + secondParam_;

            //  Across is the curve's own corner rather than the parameter's
            //  fraction of its range: the picture draws frequency logarithmically
            //  and a dot at the linear fraction would sit off the corner it
            //  names. Up is the vertical parameter's fraction, because that axis
            //  is not drawn from anything the curve has a landmark for.
            //  ★ The handle sits on the *parameter*, not on the driven value the
            //  curve is drawn from. Both halves of this used to disagree: the
            //  vertical one read normOf (the raw control) while the horizontal
            //  read shown_.hz (the audio-rate readout, one engine block behind
            //  and smoothed besides), so a drag moved the dot down and up
            //  perfectly and sideways not at all. Measured 2026-11-16 with the
            //  in-app check: dx 60 gave a 7.98-note change and a handle that
            //  moved 0.0px, while dy -40 moved the handle -40.0px. A handle is
            //  "the number you are dragging", so it is the number the drag
            //  wrote; an LFO on the cutoff therefore swings the *curve* past a
            //  dot that stays where the knob is, which is what the Eq's handles
            //  already do.
            const float rawNote = engineRawValue (proc_, across);
            const float x = juce::jlimit (plot_.getX(), plot_.getRight(),
                                          fxview::xForHz (plot_, (double) fxview::hzForNoteValue (rawNote)));

            //  ★ On the curve, not at the resonance's fraction of its range.
            //  The fraction version put the ring in the middle of the picture
            //  while the corner it named sat up at the pass band - a dot with no
            //  visible relationship to the line, which is why the picture read
            //  as something you look at rather than something you pull.
            //
            //  Both coordinates are computed from the *parameters*, for the same
            //  reason the horizontal one is: a handle is the number the drag
            //  writes, and a handle placed from a smoothed audio readout lags the
            //  hand. Without modulation the two are equal, so the dot sits
            //  exactly on the line; with an LFO the curve swings past a dot that
            //  stays where the knobs are, and it stays on the drawn line at its
            //  own frequency rather than leaving the picture.
            const float hzAt = fxview::hzForNoteValue (rawNote);
            Settings base = shown_;
            base.hz   = hzAt;
            base.reso = engineRawValue (proc_, down);

            const float y = secondParam_ == "resonance"
                              ? fxview::yForDb (plot_, responseDbAt (base, (double) hzAt),
                                                fxview::DbWindow::filterMagnitude())
                              : plot_.getY() + plot_.getHeight() * (1.0f - fxview::normOf (proc_, down));

            setGrabs ({ { { x, y }, { across, down }, across, "cutoff" } });
        }

        bool moveGrab (int h, juce::Point<int> delta) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;

            //  Across is inverted through the picture's own map rather than
            //  scaled by the parameter's range: the axis is logarithmic in
            //  frequency and the parameter is a note, so a range fraction per
            //  pixel drifts (measured 64.2px of travel for a 60px drag). Down
            //  keeps fxdrag::apply's arithmetic, which is exact here because
            //  that axis *is* linear in resonance.
            const auto& axes = grabs()[(size_t) h].axes;
            bool moved = false;

            if (delta.x != 0 && ! axes.across.empty())
            {
                const float hz0 = fxview::hzForNoteValue (engineRawValue (proc_, axes.across));
                const double hz1 = fxview::hzForX (plot_, fxview::xForHz (plot_, hz0) + (float) delta.x);
                moved = fxview::nudge (proc_, axes.across,
                                       fxview::noteForHz (hz1) - fxview::noteForHz (hz0)) || moved;
            }

            if (delta.y != 0 && ! axes.down.empty())
            {
                //  ★ The vertical axis stays a fraction of the *parameter*
                //  rather than of the picture, and that is a deliberate
                //  exception to everything above. Bisecting the curve for a
                //  1:1 vertical drag was tried and measured: the resonance's
                //  whole travel is about 22px of a 125px plot (the level window
                //  spans 66dB, a peak reaches 12 of them), so a 40px drag asked
                //  for more than the axis could give and slammed the parameter
                //  to 1.0 after 10px of visible movement. A handle that is on
                //  the line and a vertical drag that is one pixel per pixel
                //  cannot both be true on this picture; the line wins, because
                //  being able to see the handle is what makes the picture worth
                //  dragging at all. Precision went to the wheel instead - see
                //  wheelGrab, one notch for 2%.
                moved = fxview::nudge (proc_, axes.down,
                                       -(float) delta.y * fxview::rangeOf (axes.down)
                                           / juce::jmax (1.0f, plot_.getHeight())) || moved;
            }

            if (! moved)
                return false;

            // The gesture, not only its result: a drag that changed nothing and
            // a drag that never arrived look the same from the outside, and the
            // arithmetic (travel x range / width) is only checkable against the
            // travel the app itself measured.
            if (moddrag::traceEnabled())
            {
                const float w = juce::jmax (1.0f, plot_.getWidth());
                const float hh = juce::jmax (1.0f, plot_.getHeight());
                moddrag::trace ("filterdrag  " + juce::String (prefix_)
                                + " dx " + juce::String (delta.x)
                                + " dy " + juce::String (delta.y)
                                + " w " + juce::String ((int) w)
                                + " h " + juce::String ((int) hh)
                                + " cutoff " + juce::String (engineRawValue (proc_, prefix_ + "cutoff"), 2)
                                + " reso " + juce::String (engineRawValue (proc_, prefix_ + secondParam_), 4));
            }

            return true;
        }

        // The merged FILTER column edits one filter at a time and shows both.
        // This view owns the pair: `prefix_` is the filter the controls and the
        // selector bar act on, and the other one is drawn behind it, dimmed, so
        // the two responses can be read against each other - the reason to put
        // them on one picture instead of two.
        void setActiveFilter (int filterNumber)
        {
            const std::string active = "filter_" + std::to_string (filterNumber) + "_";
            if (active == prefix_)
                return;
            std::swap (prefix_, otherPrefix_);
            bar_.setWavetableName (modelName (shown_.model) + " : "
                                   + filterdraw::styleName (shown_.model, shown_.style));
            syncFromEngine();
        }

        int activeFilter() const { return prefix_ == "filter_1_" ? 1 : 2; }

        //  ---- the model strip belongs to the column, not to the picture ----
        //  The merged FILTER column fills the row under its name with nothing
        //  (the oscillator fills it with four readouts), while the strip and
        //  the caption line under it were eating 17 + 11 px out of the curve.
        //  Handing the strip to the column puts it on that empty row and gives
        //  the picture its height back - the same trade WaveView::handOffNameBar
        //  makes for the wavetable name, on the same row.
        WavetableBar& nameBar() { return bar_; }

        void handOffNameBar (juce::Component& host)
        {
            if (barHandedOff_)
                return;

            removeChildComponent (&bar_);
            host.addAndMakeVisible (bar_);
            barHandedOff_ = true;

            //  Nothing left up here to reserve: no strip, and no caption line
            //  (the readout it carried - model, Hz, Q, on/off - is on the strip
            //  itself and on the knobs below).
            topInset_ = 0;
            setCaptionVisible (false);
            resized();
            repaint();
        }

        bool nameBarHandedOff() const { return barHandedOff_; }

        // A lone filter (a dock tile, say) has no pair to compare against, so
        // the background curve is switched off rather than drawn against
        // itself.
        void setShowsOtherFilter (bool on)
        {
            if (on == otherOnScreen_)
                return;
            otherOnScreen_ = on;
            repaint();
        }

        void resized() override
        {
            // The selector bar takes a strip at the top, the caption keeps its
            // own line under it, and the response curve takes what is left -
            // the same split the waveform column uses. A view built without the
            // bar has no inset, and one without a caption no caption line, so
            // the curve gets the whole rectangle: that is the case the FX band
            // relies on, where 125px of band leaves the plot 119 and the shape
            // has to hold its own next to the knobs.
            auto r = getLocalBounds().reduced (3);
            if (topInset_ > 0)
            {
                auto barRow = r.removeFromTop (kBarH);
                if (barMaxW_ > 0)
                    barRow.setWidth (juce::jmin (barRow.getWidth(), barMaxW_));
                bar_.setBounds (barRow);
                r.removeFromTop (osui::metrics::kGapHair);
            }
            if (captionVisible_)
                r.removeFromTop ((int) kCaptionH);
            plot_ = r.toFloat();

            // This view lays its own plot out (the selector bar and the caption
            // line are stepped off it), so the base class's resized never runs
            // and its rebuildGrabs never fires. Once per layout is enough.
            rebuildGrabs();

            //  The strip's own geometry, for the same reason the distortion's
            //  head row has one: on this machine a hand cannot be simulated, so
            //  "is the bar where the picture starts, and is the picture still
            //  tall enough to hold a peak" has to be answerable from a log.
            if (moddrag::traceEnabled() && topInset_ > 0)
                moddrag::trace ("ffxbar  bar " + bar_.getBounds().toString()
                                + "  plot " + plot_.toString()
                                + "  model " + juce::String ((int) engineRawValue (proc_, prefix_ + "model")));
        }

        void syncFromEngine() override
        {
            //  ---- the drag chain, proved from inside -----------------------
            //
            //  Mouse injection on this machine stopped reaching the app's
            //  components on 2026-11-15, so what a hand would do is done here
            //  instead: the same moveGrab the pointer calls, with a known
            //  travel, and both the parameter and the handle's position read
            //  back. A handle that moves 60px for a 60px drag is "跟手"; one
            //  that moves 30 is not, and the two failures - the parameter not
            //  being written at all, and the handle being placed on a different
            //  number than the one the drag writes - look identical on screen.
            if (! selftest_ && std::getenv ("ERRA_FX_SELFTEST") != nullptr
                && editable() && ! grabs().empty())
            {
                selftest_ = true;

                const std::string across = prefix_ + "cutoff";
                const std::string down   = prefix_ + secondParam_;

                const float c0 = engineRawValue (proc_, across);
                const float r0 = engineRawValue (proc_, down);
                const auto  p0 = grabs()[0].at;

                moveGrab (0, { 60, 0 });
                rebuildGrabs();
                const auto  p1 = grabs()[0].at;
                const float c1 = engineRawValue (proc_, across);

                moveGrab (0, { 0, -40 });
                rebuildGrabs();
                const auto  p2 = grabs()[0].at;
                const float r1 = engineRawValue (proc_, down);

                moddrag::trace ("selftest  cut " + juce::String (c0, 2) + " -> " + juce::String (c1, 2)
                                + "  reso " + juce::String (r0, 4) + " -> " + juce::String (r1, 4)
                                + "  x " + juce::String (p0.x, 1) + " -> " + juce::String (p1.x, 1)
                                + "  (moved " + juce::String (p1.x - p0.x, 1) + " for dx 60)"
                                + "  y " + juce::String (p0.y, 1) + " -> " + juce::String (p2.y, 1)
                                + "  (moved " + juce::String (p2.y - p0.y, 1) + " for dy -40)"
                                + "  plot " + juce::String (plot_.getWidth(), 0)
                                + "x" + juce::String (plot_.getHeight(), 0)
                                //  The press-anywhere path, which a dead mouse
                                //  cannot exercise: a press at the far left and
                                //  the far right of the picture must still name
                                //  the one handle, or the gesture silently does
                                //  nothing over 98% of the width it covers.
                                + "  anywhere " + juce::String (grabsAnywhere() ? 1 : 0)
                                + "  near-left " + juce::String (nearestGrab ({ plot_.getX() + 2.0f, plot_.getCentreY() }))
                                + "  near-right " + juce::String (nearestGrab ({ plot_.getRight() - 2.0f, plot_.getCentreY() }))
                                + "  near-far-top " + juce::String (nearestGrab ({ plot_.getX() + 2.0f, plot_.getY() + 2.0f })));
            }

            Settings s = readSettings (prefix_);
            Settings o = readSettings (otherPrefix_);
            const bool otherChanged = ! o.sameAs (other_);
            other_ = o;

            // The strip's pill names the pair, so the selector reads before
            // the arrows are even touched.
            bar_.setWavetableName (modelName (s.model) + " : "
                                   + filterdraw::styleName (s.model, s.style));

            if (moddrag::traceEnabled() && isShowing() && bar_.isShowing())
                moddrag::trace ("filterbar  screen " + bar_.getScreenBounds().toString());

            // Published before the early return so a test can read the numbers
            // the curve is actually drawn from on every tick, modulated or not.
            // hz/reso/blend/spread come from readSettings(), which asks the
            // engine for the driven value, so an LFO on cutoff shows up here.
            if (moddrag::traceEnabled() && isShowing())
            {
                juce::String line = "filtercurve  " + juce::String (prefix_)
                                  + "  hz " + juce::String (s.hz, 2)
                                  + "  reso " + juce::String (s.reso, 4)
                                  + "  blend " + juce::String (s.blend, 4)
                                  + "  spread " + juce::String (s.spread, 4)
                                  + "  model " + juce::String (s.model)
                                  + "  style " + juce::String (s.style)
                                  + "  on " + juce::String (s.on ? 1 : 0)
                                  // Combo and Phase are drawn from the shader's
                                  // uniforms now, so the uniforms themselves are
                                  // published: the curve can be checked against
                                  // the numbers that produced it instead of
                                  // against a memory of what a comb looks like.
                                  + "  note " + juce::String (s.cutoffNote, 2)
                                  + "  trans " + juce::String (s.transpose, 2)
                                  + "  mix " + juce::String (s.mix, 4);

                if (s.model == 6)
                {
                    const auto u = filterdraw::combFilterUniforms (
                        (double) s.cutoffNote, (double) s.reso, (double) s.blend,
                        s.style, (double) s.transpose, (double) s.mix);
                    line += "  comb res " + juce::String (u.resonance, 4)
                          + " drive " + juce::String (u.drive, 4)
                          + " low " + juce::String (u.lowAmount, 4)
                          + " high " + juce::String (u.highAmount, 4)
                          + " c1 " + juce::String (u.cutoff1, 2)
                          + " c2 " + juce::String (u.cutoff2, 2);
                }
                else if (s.model == 7)
                {
                    const auto u = filterdraw::phaserFilterUniforms (
                        (double) s.cutoffNote, (double) s.reso, (double) s.blend,
                        s.style, (double) s.mix);
                    line += "  phase res " + juce::String (u.resonance, 4)
                          + " db24 " + juce::String (u.db24, 1)
                          + " p1 " + juce::String (u.peak1, 4)
                          + " p3 " + juce::String (u.peak3, 4)
                          + " p5 " + juce::String (u.peak5, 4);
                }

                moddrag::trace (line);
            }

            //  The signal first, and before the early return below: the curve
            //  only changes when a setting moved, while the sound behind it
            //  changes every tick. On this pedal the backdrop earns its place
            //  more than on the EQ, because a resonance peak can be *landed* on
            //  a harmonic instead of guessed at - which is the one thing a
            //  response curve alone cannot show.
            //
            //  ⚠ What it shows is the master bus: the whole chain's output, not
            //  the signal at F.FX's own output. vital's order puts flanger,
            //  phaser, reverb and the frequency shifter *after* this pedal
            //  (constants::Effect), so with a big reverb the backdrop is washed
            //  out and is what the patch sounds like rather than what the filter
            //  did. A buffer at the filter's own output would need StereoMemory
            //  in vital's FilterModule - an engine change, deliberately not
            //  taken.
            if (spectrumOn_
                && spectrum_.update (proc_,
                                     isShowing()
                                       && plot_.getWidth() >= fxview::SpectrumScope::kMinWidth,
                                     "ffxspec"))
                repaint();

            if (s.sameAs (shown_) && ! otherChanged)
                return;
            shown_ = s;

            setCaption (modelName (s.model) + "  "
                        + filterdraw::styleName (s.model, s.style) + "   "
                        + fxview::hzText (s.hz) + "   Q "
                        + juce::String (juce::roundToInt (s.reso * 100.0f)) + "%"
                        + (s.on ? juce::String() : juce::String ("   OFF")));
            rebuildGrabs();
            repaint();
        }

        struct Settings
        {
            float hz = 440.0f, reso = 0.0f, blend = 0.0f, spread = 0.0f;
            // Combo and Phase are drawn by the two ported shaders, and those want
            // the filter's own numbers rather than the display ones: the cutoff
            // as the raw midi note the shader is written in, the comb's blend
            // offset, and the dry/wet the response is finally blended with.
            float cutoffNote = 60.0f, transpose = 42.0f, mix = 1.0f;
            int model = 0, style = 0;
            bool on = true;

            bool sameAs (const Settings& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-3f; };
                return near (hz, o.hz) && near (reso, o.reso) && near (blend, o.blend)
                    && near (spread, o.spread) && near (cutoffNote, o.cutoffNote)
                    && near (transpose, o.transpose) && near (mix, o.mix)
                    && model == o.model && style == o.style
                    && on == o.on;
            }
        };

    private:
        Settings readSettings (const std::string& prefix) const
        {
            Settings s;
            s.hz      = hzFor (prefix + "cutoff");
            // Driven, not raw: Vital's FilterResponse reads every one of these
            // through getOutputsTotal(outputs_, slider->getValue())
            // (filter_response.cpp:356-370), which is the modulated value, so an
            // LFO on cutoff/resonance swings the drawn curve with it. An
            // unmodulated control still reads as itself - drivenControlValue
            // falls back when the modulator is inactive, and liveValue below
            // falls back when the filter is not running at all.
            s.reso    = juce::jlimit (0.0f, 1.0f, liveValue (prefix + secondParam_));
            s.blend   = liveValue (prefix + "blend");
            // The two shader-driven models are handed the filter's own numbers,
            // so the curve cannot disagree with the sound: the raw cutoff note
            // (the parameter *is* a midi note - synth_parameters.cpp:623), the
            // comb blend offset, and the filter's dry/wet.
            s.cutoffNote = liveValue (prefix + "cutoff");
            s.transpose  = liveValue (prefix + "blend_transpose");
            s.mix        = juce::jlimit (0.0f, 1.0f, liveValue (prefix + "mix"));
            // Discrete settings stay raw: a switch or a model number is picked,
            // not swept, and Vital leaves those on the plain slider too.
            s.on      = engineRawValue (proc_, prefix + "on") >= 0.5f;
            s.model   = juce::roundToInt (engineRawValue (proc_, prefix + "model"));
            s.style   = juce::roundToInt (engineRawValue (proc_, prefix + "style"));
            s.spread  = liveValue (prefix + "formant_spread");
            return s;
        }

        // What a control is worth right now: the driven readout when there is
        // one to read, and the control's own value when the thing that fills it
        // is not running. The reasoning is fxview::liveValue's, beside the other
        // picture that needs it; this is the view's own gate.
        float liveValue (const std::string& name) const
        {
            return fxview::liveValue (proc_, gatePrefix_, name);
        }

        // How much travel one parameter's whole range is worth, and the
        // read-modify-write that turns travel into a value, are fxview::rangeOf
        // and fxview::nudge: the band's other picture needs the same two, and
        // the arithmetic that uses them is fxdrag::apply.

        // One write path for anything that picks a model/style pair, so the
        // strip's arrows and the list behind its name cannot come to disagree
        // about which two parameters carry the choice.
        void applyModelStyle (int model, int style)
        {
            proc_.setControlValue (prefix_ + "model", (vital::mono_float) model);
            proc_.setControlValue (prefix_ + "style", (vital::mono_float) style);
            syncFromEngine();
        }

        // What the strip's name opens. Two levels - model, then that model's
        // styles - because the style list is model-dependent (analog five,
        // diode two, comb six) and a flat list of the pairs would read as
        // twenty-eight unrelated names, losing the one fact the pair is built
        // on. Ticks at both levels, so the menu answers "where am I" as well as
        // "what else is there".
        void chooseModel()
        {
            const int models = filterdraw::numModels();
            if (models <= 0)
                return;

            const int currentModel =
                juce::jlimit (0, models - 1,
                              juce::roundToInt (engineRawValue (proc_, prefix_ + "model")));
            const int currentStyle =
                juce::jlimit (0, filterdraw::numStyles (currentModel) - 1,
                              juce::roundToInt (engineRawValue (proc_, prefix_ + "style")));

            juce::PopupMenu top;
            for (int model = 0; model < models; ++model)
            {
                juce::PopupMenu styles;
                for (int style = 0; style < filterdraw::numStyles (model); ++style)
                    styles.addItem (kItemBase * model + style + 1,
                                    filterdraw::styleName (model, style), true,
                                    model == currentModel && style == currentStyle);

                top.addSubMenu (modelName (model), styles, true, nullptr,
                                model == currentModel);
            }

            showBarMenu (bar_.namePill(), std::move (top), this,
                         [] (FilterResponseView& v, int result)
                         {
                             const int id = result - 1;
                             const int model = id / kItemBase;
                             const int style = id % kItemBase;
                             if (model < filterdraw::numModels()
                                 && style < filterdraw::numStyles (model))
                                 v.applyModelStyle (model, style);
                         });
        }

        // Item ids carry the pair rather than a running count, so nothing has to
        // survive between building the menu and reading the answer. One more
        // than the longest style list (comb's six), with room to spare.
        static constexpr int kItemBase = 16;

        // One notch through the model/style pair, vital's prev/next semantics:
        // the styles run out into the next model and wrap around the last.
        void step (int direction)
        {
            int model = juce::roundToInt (engineRawValue (proc_, prefix_ + "model"));
            int style = juce::roundToInt (engineRawValue (proc_, prefix_ + "style"));
            const int models = filterdraw::numModels();
            if (models <= 0)
                return;
            model = juce::jlimit (0, models - 1, model);
            style = juce::jlimit (0, filterdraw::numStyles (model) - 1, style);

            style += direction;
            if (style >= filterdraw::numStyles (model))
            {
                model = (model + 1) % models;
                style = 0;
            }
            else if (style < 0)
            {
                model = (model + models - 1) % models;
                style = filterdraw::numStyles (model) - 1;
            }

            applyModelStyle (model, style);
        }
    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 8.0f || r.getHeight() < 8.0f)
                return;

            // Where the picture is, published for the same reason filterbar and
            // filtercurve are. It exists because of a limit of the other two: a
            // curve drawn from the wrong horizontal axis has correct uniforms
            // and a correct vertical shape, so nothing but the position of the
            // picture can show it. Two octaves of cutoff is a fixed fraction of
            // the plot's width, so measuring the shift needs the plot's width -
            // and this is the only thing that knows it.
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("filterplot  " + juce::String (prefix_) + "  screen "
                                + localAreaToGlobal (r.toNearestInt()).toString());

            // One frequency and level window for the whole band - fxview's, so
            // this curve and a delay's pass band read on the same scale. The
            // level window here is the *filter* one, which is the family it is
            // right for: a magnitude is read downwards from its pass band.
            const auto window = fxview::DbWindow::filterMagnitude();
            auto xFor = [&] (double hz) { return fxview::xForHz (r, hz); };
            auto yFor = [&] (double db) { return fxview::yForDb (r, db, window); };

            //  The signal, first, so the grid and the curve are read on top of
            //  it: the master bus is context for the shape, not a second shape.
            //  Drawn to the bottom edge rather than 11px above it - unlike the
            //  EQ this picture has no row of decade words to leave clear, its
            //  grid runs the whole height.
            if (spectrumOn_)
                spectrum_.draw (g, r, r.getBottom(), accent_.base);

            // Decade grid, and the 0dB line it is read against.
            g.setColour (osui::kBody.withAlpha (0.18f));
            for (double hz = 100.0; hz < fxview::kFMax; hz *= 10.0)
                g.drawVerticalLine ((int) xFor (hz), r.getY(), r.getBottom());
            g.setColour (osui::kBody.withAlpha (0.35f));
            g.drawHorizontalLine ((int) yFor (0.0), r.getX(), r.getRight());

            // One path per filter. The idealised response is a function of the
            // settings alone, so the same builder serves the active curve and
            // the dimmed one behind it.
            auto buildCurve = [&] (const Settings& s)
            {
                juce::Path p;
                const int steps = juce::jmax (32, (int) r.getWidth());

                //  The shape lives in responseDbAt, next to the handle that has
                //  to sit on it - one function, so the line and the dot cannot
                //  disagree about where the line is. That means the two shader
                //  models rebuild their uniforms per point instead of once per
                //  curve; the cost is a fraction of a millisecond for both
                //  curves at 968 steps, and it buys the guarantee.
                for (int i = 0; i <= steps; ++i)
                {
                    const double t = (double) i / (double) steps;
                    const double hz = fxview::kFMin * std::pow (fxview::kFMax / fxview::kFMin, t);

                    const float x = xFor (hz);
                    const float y = yFor (responseDbAt (s, hz));
                    if (i == 0)
                        p.startNewSubPath (x, y);
                    else
                        p.lineTo (x, y);
                }
                return p;
            };

            // The other filter is context, not the subject: same accent, no
            // fill, a third of the opacity, so the pair reads as a comparison
            // without the background line competing to be edited. Its own enable
            // is not folded in here - both filters being off is the factory
            // state, and hiding the background curve then would leave the graph
            // with nothing to compare against, which is the whole point of the
            // merged column.
            if (otherOnScreen_)
            {
                juce::Path back = buildCurve (other_);
                g.setColour (accent_.base.withAlpha (0.26f));
                g.strokePath (back, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
            }

            juce::Path p = buildCurve (shown_);

            // A switched-out active filter still has to read as the one being
            // edited - the tab says so, and the curve says so with a solid line
            // where the background one is thin. The word is the final tell.
            if (! shown_.on)
            {
                fxview::drawBypassed (g, r);
                g.setColour (accent_.base.withAlpha (0.75f));
                g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));

                //  The dot stays: a switched-out filter still has a cutoff, and
                //  the point of a handle is that the picture can be edited
                //  wherever it is drawn.
                if (! grabs().empty())
                    fxview::drawHandle (g, grabs()[0].at, accent_.base, hovered() == 0);
                return;
            }

            auto filled = juce::Path (p);
            filled.lineTo (r.getRight(), yFor (window.bottom));
            filled.lineTo (r.getX(), yFor (window.bottom));
            filled.closeSubPath();

            g.setColour (accent_.base.withAlpha (neu::areaAlpha (0.14f)));
            g.fillPath (filled);
            g.setColour (accent_.base.withAlpha (0.28f));
            g.strokePath (p, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));

            // The corner, so the number in the caption has somewhere to be.
            const float cx = xFor ((double) shown_.hz);
            if (cx > r.getX() && cx < r.getRight())
            {
                g.setColour (accent_.tip.withAlpha (0.8f));
                g.drawVerticalLine ((int) cx, r.getY(), r.getBottom());
            }

            if (! grabs().empty())
                fxview::drawHandle (g, grabs()[0].at, accent_.base, hovered() == 0);
        }

    private:
        //  The magnitude, in dB, at one frequency: the same arithmetic the
        //  drawing uses, in a form that can be asked about a single point.
        //
        //  It exists because the handle has to sit *on* the curve. The handle's
        //  height used to be the resonance's fraction of its range, which is a
        //  number with no relationship to where the line is drawn: at the
        //  default settings the ring floated in the middle of the picture while
        //  the corner it named was up at the pass band, and nothing on the
        //  picture said "this is the thing you can pull". See rebuildGrabs.
        double responseDbAt (const Settings& s, double hz) const
        {
            const auto kind = filterdraw::kindFor (s.model, s.style, s.blend);
            const int order = (s.style == 1 || s.model == 2) ? 2 : 1;
            // The model's own map, not a stand-in: the ring this draws has to
            // be as high as the filter's, or the knob and the picture disagree
            // about how much resonance there is. See filterdraw::qFor.
            const double q = filterdraw::qFor (s.model, s.style, (double) s.reso);
            const double w = hz / juce::jmax (1.0, (double) s.hz);

            switch (kind)
            {
                case filterdraw::Kind::formant:
                {
                    const double spacing = 1.0 + std::abs ((double) s.spread) * 1.6;
                    double db = -30.0;
                    for (int band = 0; band < 3; ++band)
                    {
                        const double centre = std::pow (spacing, band - 1);
                        const double x = std::log (w / centre) * 3.0;
                        db = juce::jmax (db, 18.0 * (double) s.reso - 6.0 - x * x * 12.0);
                    }
                    return db;
                }
                case filterdraw::Kind::comb:
                {
                    const auto u = filterdraw::combFilterUniforms (
                        (double) s.cutoffNote, (double) s.reso, (double) s.blend, s.style,
                        (double) s.transpose, (double) s.mix);
                    return filterdraw::combResponseDb (filterdraw::shaderXForHz (hz), 0.5,
                                                       u.midiCutoff, u.resonance, u.drive, u.mix,
                                                       u.lowAmount, u.highAmount,
                                                       u.cutoff1, u.cutoff2);
                }
                case filterdraw::Kind::phaser:
                {
                    const auto u = filterdraw::phaserFilterUniforms (
                        (double) s.cutoffNote, (double) s.reso, (double) s.blend, s.style,
                        (double) s.mix);
                    return filterdraw::phaserResponseDb (filterdraw::shaderXForHz (hz),
                                                         u.midiCutoff, u.resonance, u.db24,
                                                         u.peak1, u.peak3, u.peak5, u.mix);
                }
                case filterdraw::Kind::peak:
                    return juce::jlimit (-12.0, 18.0, 18.0 * (double) s.reso - 6.0)
                         * std::exp (-std::pow (std::log (w) * 2.2, 2.0));
                default:
                    return filterdraw::magnitudeDb (kind, w, q, order);
            }
        }

        // Cutoff is a MIDI note number (8..136), which is how the engine hands
        // it to the filters - vital's utils::midiNoteToFrequency, kMidi0Frequency
        // * 2 ^ (note / 12), written out here rather than included so this view
        // depends on the parameter and not on the framework header.
        // Cutoff is a MIDI note number (8..136), which is how the engine hands
        // it to the filters. Driven, matching Vital: FilterResponse's cutoff is
        // getOutputsTotal(midi_cutoff_outputs_, cutoff_slider_->getValue()), so
        // a modulator on cutoff moves the curve's corner, not just the knob.
        float hzFor (const std::string& name) const
        {
            return fxview::hzForNote (proc_, gatePrefix_, name);
        }

        static juce::String modelName (int model)
        {
            if (const auto* d = detailsFor ("filter_1_model"))
                if (d->string_lookup != nullptr && model >= 0 && model <= juce::roundToInt (d->max))
                    return juce::String (d->string_lookup[model]);
            return "FILTER";
        }

        std::string prefix_;
        std::string otherPrefix_;
        // Empty for a filter section, whose readouts are always live; set to the
        // effect's own prefix for a filter that the chain can stop running.
        std::string gatePrefix_;
        Settings shown_;
        Settings other_;
        //  Set once by the in-app drag check above; a member so the check runs
        //  on the first tick that has both a layout and a gesture, not every one.
        bool selftest_ = false;
        // The merged column draws both filters; the dock tile and any other
        // single-filter home keep the picture to themselves.
        bool otherOnScreen_ = true;
        // The parameter the vertical axis means. "resonance" on a filter
        // section; a delay's filter names its pass band's width instead.
        //
        // The default matters, and the merged column is why. Its constructor
        // does not pass a secondParam - it has no suffix to pass, the pair it
        // draws is fixed - so leaving this to default-construct made it the
        // empty string, and `prefix_ + secondParam_` composed `"filter_1_"`. The
        // engine has never heard of that name, so it read back as a constant:
        // resonance 0, for every model and every style, which silently flattened
        // the whole merged column's Q and draw the Comb as a plain filter. A
        // wrong suffix is not a compile error, is not a missing control and
        // prints no warning - it is just a number that is always zero, so the
        // default has to be one the engine knows.
        std::string secondParam_ = "resonance";
        WavetableBar bar_;
        //  True once the model strip has been handed to a column (see
        //  handOffNameBar): the picture must not reserve a strip line after it.
        bool barHandedOff_ = false;

        //  How wide the strip is allowed to be, 0 for "as wide as the row".
        //  The merged column gives it ~300px, which is what it was drawn for.
        //  The FX pedal gives it the picture's whole width - 800+ - and arrows
        //  400px away from the name they step are two buttons and a label that
        //  happen to share a row. Set by the solo constructor; see resized().
        int barMaxW_ = 0;
        static constexpr int kBarH = 17;

        //  The signal behind the curve, off unless the caller asked for it.
        //  Only the FX pedal does (FxPedals.h, PedalView::response): the merged
        //  FILTER column keeps a clean picture because its own audio-rate
        //  readouts are the point there, and a backdrop behind two overlapping
        //  curves at 300px is noise. See fxview::SpectrumScope for the transform
        //  and for why its numbers are not local to this class.
        fxview::SpectrumScope spectrum_;
        bool spectrumOn_ = false;
    };

    // ---- the filter inside a delay or a chorus ------------------------------
    //
    //  Vital draws this one on different terms from its filter sections
    //  (delay_section.h:64-93): a delay's filter is two first-order corners a
    //  fixed distance apart, and `spread` *is* that distance. So the picture is
    //  a pass band whose width is the knob - not a peak whose sharpness is - and
    //  drawing it with the resonance curve beside it would answer a question the
    //  engine does not ask. Its own class, its own maths, taken from that
    //  function line for line:
    //
    //    radius   = max(spread * 8 * 12, 0)                    (delay.h:35-37)
    //    high     = cutoff - radius, low = cutoff + radius
    //    response = gain / sqrt(1 + low_ratio^2)
    //                    * high_ratio / sqrt(1 + high_ratio^2)
    //
    //  where each ratio is how far the point is from that corner in octaves and
    //  gain is what puts the middle of the band back on the 0dB line whatever
    //  its width. Two pedals use it - DELAY and CHOR share vital's viewer and
    //  differ only in prefix - so the prefix, the gate and the second axis are
    //  arguments rather than conventions.
    class FxBandResponseView : public EngineView
    {
    public:
        // `secondParam` is a **suffix** of `prefix`, exactly as FilterResponseView
        // takes one: `"spread"` under `"delay_filter_"`. Handing either of these
        // its full parameter name composes a name the engine does not have, and
        // the axis then reads a constant and refuses every write.
        FxBandResponseView (ErraSynthAudioProcessor& proc, Accent accent,
                            const std::string& prefix, const std::string& gatePrefix,
                            const std::string& secondParam)
            : EngineView (proc, accent),
              prefix_ (prefix),
              gatePrefix_ (gatePrefix),
              secondParam_ (secondParam)
        {
            // The band's own plate already names the pedal, and this filter has
            // no pair to compare against.
            setCaptionVisible (false);
            setIdleTip ("This filter's pass band, from its own settings");
            syncFromEngine();
        }

        // The gesture vital puts on this picture too (delay_section.h:137-141):
        // across for the centre, up and down for the width. Interception is the
        // whole switch - EngineView starts with mouse clicks off - so a band on
        // a read-only home lets the press through instead of swallowing it.
        void setEditable (bool on) override
        {
            EngineView::setEditable (on);
            setIdleTip (on ? "Band shape - drag the dot sideways to move the centre,"
                             " up and down for the width"
                           : "This filter's pass band, from its own settings");
        }

        //  The dot sits on the band's own centre, at unity. Its height does not
        //  move with the width, because the width is what it *changes*: a dot
        //  that slid down the curve as the band widened would be reading the
        //  number back at the hand instead of stating where the band is.
        void rebuildGrabs() override
        {
            if (! editable() || plot_.getWidth() < 8.0f)
            {
                setGrabs ({});
                return;
            }

            const auto window = fxview::DbWindow::filterMagnitude();
            const float x = fxview::xForHz (plot_, (double) shown_.hz());
            const float y = fxview::yForDb (plot_, 0.0, window);

            const std::string across = prefix_ + "cutoff";
            setGrabs ({ { { x, y }, { across, prefix_ + secondParam_ },
                          across, "centre frequency" } });
        }

        bool moveGrab (int h, juce::Point<int> delta) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;

            if (! fxdrag::apply (grabs()[(size_t) h].axes, delta, plot_, proc_))
                return false;

            if (moddrag::traceEnabled())
            {
                const float w = juce::jmax (1.0f, plot_.getWidth());
                const float hh = juce::jmax (1.0f, plot_.getHeight());
                moddrag::trace ("banddrag  " + juce::String (prefix_)
                                + " dx " + juce::String (delta.x)
                                + " dy " + juce::String (delta.y)
                                + " w " + juce::String ((int) w)
                                + " h " + juce::String ((int) hh)
                                + " cutoff " + juce::String (engineRawValue (proc_, prefix_ + "cutoff"), 2)
                                + " second " + juce::String (engineRawValue (proc_, prefix_ + secondParam_), 4));
            }

            return true;
        }

        void syncFromEngine() override
        {
            const Settings s = read();

            // Published before the early return so a test can read the numbers
            // the band is actually drawn from on every tick, the way the filter
            // curve publishes its own.
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("filterband  " + juce::String (prefix_)
                                + "  hz " + juce::String (s.hz(), 2)
                                + "  spread " + juce::String (s.spread, 4)
                                + "  on " + juce::String (s.on ? 1 : 0));

            if (s.sameAs (shown_))
                return;
            shown_ = s;
            rebuildGrabs();
            repaint();
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 8.0f || r.getHeight() < 8.0f)
                return;

            // The same decade grid and 0dB line the filter curves are read
            // against, so both families of picture sit on one scale.
            const auto window = fxview::DbWindow::filterMagnitude();
            g.setColour (osui::kBody.withAlpha (0.18f));
            for (double hz = 100.0; hz < fxview::kFMax; hz *= 10.0)
                g.drawVerticalLine ((int) fxview::xForHz (r, hz), r.getY(), r.getBottom());
            g.setColour (osui::kBody.withAlpha (0.35f));
            g.drawHorizontalLine ((int) fxview::yForDb (r, 0.0, window), r.getX(), r.getRight());

            const juce::Path p = buildBand (r, shown_, window);

            // Off, drawn the way a switched-out filter curve is: a thin line,
            // the word, no fill. The pedal's LED is the switch; this says which
            // way it is thrown.
            if (! shown_.on)
            {
                fxview::drawBypassed (g, r);
                g.setColour (accent_.base.withAlpha (0.75f));
                g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));

                if (! grabs().empty())
                    fxview::drawHandle (g, grabs()[0].at, accent_.base, hovered() == 0);
                return;
            }

            juce::Path filled (p);
            filled.lineTo (r.getRight(), fxview::yForDb (r, window.bottom, window));
            filled.lineTo (r.getX(), fxview::yForDb (r, window.bottom, window));
            filled.closeSubPath();

            g.setColour (accent_.base.withAlpha (neu::areaAlpha (0.14f)));
            g.fillPath (filled);
            g.setColour (accent_.base.withAlpha (0.28f));
            g.strokePath (p, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));

            if (! grabs().empty())
                fxview::drawHandle (g, grabs()[0].at, accent_.base, hovered() == 0);
        }

    private:
        struct Settings
        {
            float note = 60.0f;      // the corner, as the MIDI note the engine uses
            float spread = 1.0f;
            bool on = true;

            // What the caption and the trace print: the same note the drawing
            // uses, turned back into the frequency a reader thinks in.
            float hz() const
            {
                return (float) (8.175798915643707 * std::pow (2.0, (double) note / 12.0));
            }

            bool sameAs (const Settings& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-3f; };
                return near (note, o.note) && near (spread, o.spread) && on == o.on;
            }
        };

        Settings read() const
        {
            Settings s;
            // Driven while the pedal runs, so an LFO on either moves the band
            // the way it moves the sound; the knob's own value while it does not
            // - fxview::liveValue's reasoning, and the reason gatePrefix_ exists
            // at all. Built as a picture of a filter the effects chain can stop.
            s.note   = fxview::liveValue (proc_, gatePrefix_, prefix_ + "cutoff");
            s.spread = fxview::liveValue (proc_, gatePrefix_, prefix_ + secondParam_);
            s.on     = fxview::running (proc_, gatePrefix_);
            return s;
        }

        // Vital's band, sampled on this page's axes.
        static juce::Path buildBand (juce::Rectangle<float> r, const Settings& s,
                                     fxview::DbWindow window)
        {
            const double radius = juce::jmax (0.0, (double) s.spread) * 8.0 * 12.0;
            const double high = (double) s.note - radius;    // the low corner
            const double low  = (double) s.note + radius;    // the high one
            // Each first-order response is 3dB down at its own corner, so this
            // is what lifts the middle back onto 0dB whatever the band's width.
            const double gain = std::pow (2.0, (high - low) / 12.0) + 1.0;

            juce::Path p;
            const int steps = juce::jmax (32, (int) r.getWidth());
            for (int i = 0; i <= steps; ++i)
            {
                const double t = (double) i / (double) steps;
                const double hz = fxview::kFMin * std::pow (fxview::kFMax / fxview::kFMin, t);
                const double note = 12.0 * std::log2 (hz / 8.175798915643707);
                const double hiRatio = std::pow (2.0, (note - high) / 12.0);
                const double loRatio = std::pow (2.0, (note - low) / 12.0);
                const double response = gain
                    * (1.0 / std::sqrt (1.0 + loRatio * loRatio))
                    * (hiRatio / std::sqrt (1.0 + hiRatio * hiRatio));
                const double db = 20.0 * std::log10 (juce::jmax (1.0e-6, response));

                const float x = fxview::xForHz (r, hz);
                const float y = fxview::yForDb (r, db, window);
                if (i == 0)
                    p.startNewSubPath (x, y);
                else
                    p.lineTo (x, y);
            }
            return p;
        }

        std::string prefix_;
        std::string gatePrefix_;
        std::string secondParam_;
        Settings shown_;
    };

    // ---- the chorus, drawn as the thing it is -------------------------------
    //
    //  What this pedal drew until now: FxBandResponseView on `chorus_cutoff` and
    //  `chorus_spread`. That is the one-pole filter Vital hangs inside the
    //  chorus's feedback path (chorus_module.cpp builds it through MultiDelay's
    //  kFilterSpread), and it was wrong twice over: it is a picture of the tone
    //  entering the delay rather than of the delay, and `chorus_spread` is that
    //  filter's *stereo* spread, not the width of the chorus. Nine of the ten
    //  parameters were invisible, and the two the dot could reach were the two
    //  that say least about what a chorus does.
    //
    //  What it draws now is the delay lines themselves. A chorus is 1-4 pairs of
    //  delay lines, each swinging around its own base delay at a phase offset of
    //  0.25/voices per pair (chorus_module.cpp:113-118):
    //
    //      delay_i = (sin(phase_i) * 0.5 + 1) * mod_depth
    //                + interpolate(delay_1, (delay_1 + delay_2) / 2, i / (n - 1))
    //
    //  so the picture is one lane per pair, across is that pair's delay in ms,
    //  the pale bar is the stretch of the axis it swings through (mod_depth
    //  doubled, because the sine runs 0.5..1.5), the thin upright is where it
    //  would sit with the modulation off, and the dot is where it is right now -
    //  read from `chorus_delays1..4`, which the engine publishes as 1/delay
    //  (sound_engine.cpp:99-101). That dot moves. A chorus that is running is
    //  four lines sweeping past each other, and that is the thing worth drawing.
    //
    //  Log axis, like the delay's timeline and for the same reason: the two
    //  delay parameters are log2 seconds (-10..-5.64, synth_parameters.cpp:314),
    //  i.e. 1 ms to 20 ms, and a linear axis would put both taps in the leftmost
    //  20 pixels of a 968px band.
    class FxChorusView : public EngineView
    {
    public:
        FxChorusView (ErraSynthAudioProcessor& proc, Accent accent, const std::string& gatePrefix)
            : EngineView (proc, accent), gatePrefix_ (gatePrefix)
        {
            setCaptionVisible (false);
            setIdleTip ("Delay across, modulation depth up, and a hairline where each"
                        " line is right now");
            syncFromEngine();
        }

        //  The two axes are the two things a hand can write, so the sentence a
        //  reader gets before touching anything had better say which is which.
        void setEditable (bool on) override
        {
            EngineView::setEditable (on);
            setIdleTip (on ? "Drag a dot sideways for its delay, up and down for the"
                             " depth; the wheel is the rate"
                           : "Delay across, modulation depth up, and a hairline where"
                             " each line is right now");
        }

        void syncFromEngine() override
        {
            const Settings s = read();

            //  ---- the drag chain, proved from inside --------------------------
            //
            //  Mouse injection on this machine stopped reaching the app's
            //  components on 2026-11-15 - even the drawer handle that had
            //  answered presses the night before stopped answering - so the one
            //  thing a hand would do is done here instead: the same moveGrab the
            //  pointer calls, with a delta, and the parameter read back. It
            //  proves the mapping and the write; it cannot prove the hit test,
            //  which is the shared 12px radius every other view already uses.
            if (! selftest_ && std::getenv ("ERRA_FX_SELFTEST") != nullptr
                && ! grabs().empty())
            {
                selftest_ = true;
                const std::string d1 = gatePrefix_ + "delay_1";
                const std::string dep = gatePrefix_ + "mod_depth";
                const float b1 = engineRawValue (proc_, d1);
                const float bd = engineRawValue (proc_, dep);

                moveGrab (0, { 60, 0 });      // across, to the right
                moveGrab (0, { 0, -40 });     // up: more depth

                moddrag::trace ("selftest  delay_1 " + juce::String (b1, 3) + " -> "
                                + juce::String (engineRawValue (proc_, d1), 3)
                                + "  depth " + juce::String (bd, 3) + " -> "
                                + juce::String (engineRawValue (proc_, dep), 3));
            }

            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxchorus  voices " + juce::String (s.voices)
                                + "  d1 " + juce::String (std::pow (2.0f, s.delay1) * 1000.0f, 2)
                                + " ms  d2 " + juce::String (std::pow (2.0f, s.delay2) * 1000.0f, 2)
                                + " ms  depth " + juce::String (s.depth, 3)
                                + "  live " + juce::String (s.live[0] * 1000.0f, 2)
                                + " " + juce::String (s.live[1] * 1000.0f, 2)
                                + " " + juce::String (s.live[2] * 1000.0f, 2)
                                + " " + juce::String (s.live[3] * 1000.0f, 2)
                                + "  on " + juce::String (s.on ? 1 : 0)
                                + "  edit " + juce::String (editable() ? 1 : 0)
                                //  The view's own corner in screen pixels. Every
                                //  attempt to derive this from the band's
                                //  rectangle has been off by a border or a name
                                //  column, and a probe that presses the wrong
                                //  pixel reads exactly like a view with no
                                //  handles at all.
                                + "  screen " + getScreenBounds().toString()
                                + "  design " + juce::String (getWidth()) + "x"
                                + juce::String (getHeight())
                                //  Where the handles actually are, in the view's
                                //  own coordinates. The band is a component
                                //  inside the editor, so a probe that wants to
                                //  press a dot has no way to work this out from
                                //  the band's rectangle alone - and the dot
                                //  moves with the depth, which is the whole
                                //  point of the picture.
                                + (grabs().empty() ? juce::String ("  dot none")
                                                   : "  dot " + grabs()[0].at.toString()
                                                     + (grabs().size() > 1
                                                            ? " " + grabs()[1].at.toString()
                                                            : juce::String())));

            if (s.sameAs (shown_))
                return;
            shown_ = s;
            //  The dots are placed from the numbers, so a new delay or a new
            //  depth moves them: without this the handles stay where the last
            //  layout put them and the picture and the pointer disagree.
            rebuildGrabs();
            repaint();
        }

    protected:
        //  The axis window, 1..64 ms. The short end is the shortest base delay
        //  the parameter allows (2^-10 s = 0.98 ms), so the bottom of every
        //  lane's travel is just inside the frame. The long end is the worst
        //  case the parameters can reach - a 20 ms base with depth 1 puts a line
        //  at 65 ms - because a chorus sweeps by an absolute 0-30 ms rather than
        //  by a proportion, so the picture has to survive the depth being turned
        //  all the way up: at 32 ms every dot in that setting sat against the
        //  right edge and four lines became one.
        static constexpr float kMinMs = 1.0f;
        static constexpr float kMaxMs = 64.0f;

        //  chorus_module.h:25 - `mod_depth * kMaxChorusModulation`, in seconds.
        static constexpr float kMaxDepthSec = 0.03f;

        static float xForMs (juce::Rectangle<float> r, float ms)
        {
            const double t = std::log2 ((double) juce::jlimit (kMinMs, kMaxMs, ms) / kMinMs)
                           / std::log2 (kMaxMs / kMinMs);
            return r.getX() + r.getWidth() * (float) t;
        }

        //  ---- the plane ------------------------------------------------------
        //
        //  Across is delay, up is modulation depth. That is the half of this
        //  redesign that matters: the first draft stacked four lanes down the
        //  height and kept the delay alone on the axes, so three quarters of the
        //  picture was a list of rows rather than a quantity. Depth is the number
        //  that makes a chorus a chorus, and now it has an axis: pulling a dot up
        //  lengthens every sweep at once, which is exactly what the sound does.
        static juce::Rectangle<float> depthArea (juce::Rectangle<float> r)
        {
            auto a = r;
            a.removeFromBottom (13.0f);        // the ms scale lives down there
            return a.reduced (0.0f, 9.0f);     // room for a dot on either edge
        }

        static float yForDepth (juce::Rectangle<float> r, float depth01)
        {
            return r.getBottom() - juce::jlimit (0.0f, 1.0f, depth01) * r.getHeight();
        }

        //  ---- the two handles ------------------------------------------------
        //
        //  Two, not four. `delay_1` and `delay_2` are the only delays a hand can
        //  write - the engine interpolates the pairs between them
        //  (chorus_module.cpp:117-118) - so the ends of the stack are the two
        //  handles and the middle pairs stay hollow: "these exist, they are not
        //  yours to move". The first draft drew four identical lanes with no way
        //  to tell which two of them a hand could take, which is most of why it
        //  did not read as something to operate.
        //
        //  Both axes on each: across is that end's delay, up and down is the
        //  depth. Depth is shared rather than per handle, because it is one
        //  number for the whole effect.
        void rebuildGrabs() override
        {
            if (! editable() || plot_.getWidth() < 60.0f)
            {
                setGrabs ({});
                return;
            }

            const auto area = depthArea (plot_);
            const int lanes = juce::jlimit (1, kMaxVoices, shown_.voices);
            const float cy = yForDepth (area, shown_.depth);
            const std::string depth = gatePrefix_ + "mod_depth";

            //  The dot rides the *middle* of the sweep, not the base delay.
            //  Those are a depth apart - at the default 0.5 that is 15 ms, four
            //  octaves to the right of a 2 ms base - and a dot parked on the base
            //  reads as an unrelated mark sitting half a picture away from the
            //  line it belongs to. Centred, the dot and its bar are one object,
            //  which is also what the hand expects to grab: pull it right and the
            //  whole bar travels.
            const auto centreMs = [this] (int lane, int count)
            {
                return (baselineSeconds (lane, count) + shown_.depth * kMaxDepthSec) * 1000.0f;
            };

            std::vector<Grab> out;

            const std::string d1 = gatePrefix_ + "delay_1";
            out.push_back (Grab { { xForMs (area, centreMs (0, lanes)), cy },
                                  fxdrag::Axes { d1, depth }, d1, "first delay" });

            if (lanes > 1)
            {
                //  The last pair sits on the *average* of the two delays, so
                //  pulling this dot writes delay 2 at half the distance the hand
                //  travels - the same relationship an EQ shelf's dot has to its
                //  gain, and the reason the dot rides the line instead of being
                //  parked where the number happens to be.
                const std::string d2 = gatePrefix_ + "delay_2";
                out.push_back (Grab { { xForMs (area, centreMs (lanes - 1, lanes)), cy },
                                      fxdrag::Axes { d2, depth }, d2, "second delay" });
            }

            setGrabs (std::move (out));
        }

        bool moveGrab (int h, juce::Point<int> delta) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;
            return fxdrag::apply (grabs()[(size_t) h].axes, delta, depthArea (plot_), proc_);
        }

        //  The wheel on either dot is the LFO's speed. It is the one number on
        //  this pedal with no place on the plane: delay and depth are positions,
        //  rate is how fast a dot travels, and a picture of a position cannot
        //  carry a velocity. 0.08 per step is roughly 6% of the parameter's
        //  9-octave range - fine enough to tune a chorus, coarse enough to cross
        //  it in a single flick.
        bool wheelGrab (int h, int steps) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;
            if (! fxview::nudge (proc_, gatePrefix_ + "frequency", (float) steps * 0.08f))
                return false;
            syncFromEngine();
            return true;
        }

        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 60.0f || r.getHeight() < 30.0f)
                return;

            const float alpha = shown_.on ? 1.0f : 0.5f;

            //  The ms scale's own strip: the *bottom* 13, which is exactly what
            //  depthArea() takes off, so the numbers land in the band the plot
            //  was already not using. This used to be `auto foot = r;
            //  foot.removeFromBottom (13.0f);` with the returned strip thrown
            //  away - so `foot` meant "everything above the scale", the numbers
            //  printed along the top edge, the reserved 13 stayed empty, and the
            //  first of them ("2") landed on the depth note that used to share
            //  that corner. One discarded return, three symptoms.
            auto strip = r;
            const auto foot = strip.removeFromBottom (13.0f);
            const auto area = depthArea (r);

            // ---- the delay grid ----------------------------------------------
            //  One line per octave, labelled only where a label fits: the same
            //  picture is 962px in this band and 89px on a card.
            const bool labels = r.getWidth() > 200.0f;
            for (float ms = 1.0f; ms <= kMaxMs; ms *= 2.0f)
            {
                const float x = xForMs (area, ms);
                g.setColour (osui::kBody.withAlpha (0.14f));
                g.drawVerticalLine ((int) x, area.getY(), area.getBottom());

                //  Not 1: that line is the frame's own left edge, and a label
                //  centred on it is half outside the picture.
                if (! labels || (ms != 2.0f && ms != 4.0f && ms != 8.0f
                                 && ms != 16.0f && ms != 32.0f))
                    continue;

                g.setColour (osui::kBody.withAlpha (0.62f));
                g.setFont (osui::labelFont (9.5f));
                g.drawText (juce::String ((int) ms),
                            juce::Rectangle<float> (x - 12.0f, foot.getY() + 1.0f, 24.0f, 12.0f),
                            juce::Justification::centred, false);
            }

            // ---- the depth grid ----------------------------------------------
            //  Three lines, no numbers: the axis is read off the foot, and a
            //  column of "0 / 15 / 30" down the left would be a third row of type
            //  in a band that is already carrying two.
            for (int i = 0; i <= 2; ++i)
            {
                g.setColour (osui::kBody.withAlpha (i == 0 ? 0.28f : 0.10f));
                g.drawHorizontalLine ((int) yForDepth (area, 0.5f * (float) i),
                                      area.getX(), area.getRight());
            }

            // ---- the lines ---------------------------------------------------
            const int lanes = juce::jlimit (1, kMaxVoices, shown_.voices);
            const float cy = yForDepth (area, shown_.depth);
            const float swing = shown_.depth * kMaxDepthSec;

            for (int i = 0; i < lanes; ++i)
            {
                const bool end = (i == 0 || i == lanes - 1);
                const float base = baselineSeconds (i, lanes);

                //  The stretch of the axis this pair sweeps. Faint for the pairs
                //  the engine interpolates, so the two a hand can take are the
                //  two that read first.
                const float x0 = xForMs (area, (base + 0.5f * swing) * 1000.0f);
                const float x1 = xForMs (area, (base + 1.5f * swing) * 1000.0f);
                g.setColour (accent_.base.withAlpha ((end ? 0.26f : 0.11f) * alpha));
                g.fillRect (juce::Rectangle<float> (x0, cy - 1.0f,
                                                    juce::jmax (1.5f, x1 - x0), 2.0f));

                //  Where it is right now: a hairline rather than a second dot,
                //  because a dot sitting under the hand would be dragged and
                //  this one cannot be. It is the live value, so it moves.
                const float live = shown_.live[i] > 0.0f ? shown_.live[i] : base + swing;
                const float xl = xForMs (area, live * 1000.0f);
                g.setColour (accent_.tip.withAlpha (0.85f * alpha));
                g.fillRect (juce::Rectangle<float> (xl - 0.75f, cy - 8.0f, 1.5f, 16.0f));

                //  ...and the mark the hand takes: the middle of that stretch,
                //  which is where the line spends its time (the sine runs
                //  0.5..1.5 around a mean of 1.0). Sitting in the bar rather
                //  than on the base delay is what makes the two read as one
                //  object - the base is four octaves to the left at the default
                //  depth, and a dot parked out there looks like a stray mark.
                const float xb = xForMs (area, (base + swing) * 1000.0f);
                if (end)
                {
                    g.setColour (accent_.base.withAlpha (alpha));
                    g.fillEllipse (xb - 4.5f, cy - 4.5f, 9.0f, 9.0f);
                }
                else
                {
                    g.setColour (accent_.base.withAlpha (0.5f * alpha));
                    g.drawEllipse (xb - 2.5f, cy - 2.5f, 5.0f, 5.0f, 1.2f);
                }
            }

            // ---- the unit ----------------------------------------------------
            //  Only where the numbers are. The note that used to sit on the top
            //  edge ("depth 0-30 ms") is gone: it was pinned to r.getY(), so on
            //  a card it was cut in half by the rounded frame and read as a
            //  smudge, and on the big plot it just repeated what the three
            //  horizontal rules already say. The same rule the numbers follow
            //  applies to their unit - a label only where one fits.
            if (labels)
            {
                g.setColour (osui::kBody.withAlpha (0.62f * alpha));
                g.setFont (osui::labelFont (9.5f));
                g.drawText ("ms", juce::Rectangle<float> (foot.getRight() - 22.0f,
                                                          foot.getY() + 1.0f, 20.0f, 12.0f),
                            juce::Justification::right, false);
            }

            if (! shown_.on)
                fxview::drawBypassed (g, r);
        }

    private:
        static constexpr int kMaxVoices = 4;   // chorus_voices is 1..4

        struct Settings
        {
            //  The two base delays as the engine stores them: log2 seconds.
            float delay1 = -9.0f;
            float delay2 = -7.0f;
            float depth  = 0.5f;
            int   voices = 4;
            bool  on = true;

            //  Each pair's instantaneous delay, in seconds, from the engine's
            //  own status outputs. 0 where nothing has been published.
            float live[kMaxVoices] { 0.0f, 0.0f, 0.0f, 0.0f };

            bool sameAs (const Settings& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-3f; };
                if (! near (delay1, o.delay1) || ! near (delay2, o.delay2)
                    || ! near (depth, o.depth) || voices != o.voices || on != o.on)
                    return false;

                //  Tighter, because these are the animation: a 30 ms sweep
                //  moves a lane about 0.4 ms per frame, and a 1e-3 tolerance
                //  would drop most of those steps and stutter.
                for (int i = 0; i < kMaxVoices; ++i)
                    if (std::abs (live[i] - o.live[i]) > 2.0e-5f)
                        return false;
                return true;
            }
        };

        Settings read() const
        {
            Settings s;
            s.delay1 = engineRawValue (proc_, gatePrefix_ + "delay_1");
            s.delay2 = engineRawValue (proc_, gatePrefix_ + "delay_2");
            s.depth  = engineRawValue (proc_, gatePrefix_ + "mod_depth");
            s.voices = juce::jlimit (1, kMaxVoices,
                                     juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "voices")));
            s.on     = fxview::running (proc_, gatePrefix_);

            for (int i = 0; i < kMaxVoices; ++i)
            {
                const float hz = fxview::statusValue (
                    proc_, gatePrefix_ + "delays" + std::to_string (i + 1));
                s.live[i] = hz > 1.0e-3f ? 1.0f / hz : 0.0f;
            }
            return s;
        }

        //  The engine's own baseline, transcribed (chorus_module.cpp:117-118):
        //  pair 0 sits on `delay_1`, the last pair on the average of the two,
        //  and the ones between are interpolated across that. In seconds.
        float baselineSeconds (int i, int lanes) const
        {
            const float d1 = std::pow (2.0f, shown_.delay1);
            const float d2 = std::pow (2.0f, shown_.delay2);
            if (lanes <= 1)
                return d1;

            const float average = (d1 + d2) * 0.5f;
            const float t = (float) i / (float) (lanes - 1);
            return d1 + (average - d1) * t;
        }

        std::string gatePrefix_;
        Settings shown_;
        bool selftest_ = false;
    };

    // ---- an equaliser's worth of corners ------------------------------------
    //
    //  Vital draws its EQ as one curve with three whole bands behind it
    //  (editor_components/equalizer_response.cpp:450-470): each band's cutoff,
    //  resonance and gain go into computeFilterCoefficients() and the three come
    //  out as the single line drawResponse() paints. It is also the class vital
    //  hands its *reverb* - the same picture, set up with two shelf pairs
    //  instead of three full bands (reverb_section.cpp:79-83). So this is one
    //  picture with a stack behind it and two pedals that differ only in which
    //  stack, not two classes.
    //
    //  What a band's `mode` switch does is vital's too, read off the buttons it
    //  hangs them on (equalizer_section.cpp:45-64, :280-289): the low band
    //  toggles to a 12dB high-pass, the middle one to a notch, the high band to
    //  a 12dB low-pass - and the shelf each replaces is the side it sits on.
    //
    //  The curve is the **sum of the bands' dB**, which is how a band display is
    //  read: exact where the bands are apart, and the same answer vital's shader
    //  gives by summing its three amounts.
    class FxSectionStackView : public EngineView
    {
    public:
        //  The EQ's three bands, and only those. It used to take a flag and
        //  build a second stack for the reverb's two shelf pairs; the reverb has
        //  a picture of its own now (FxReverbView, below), so the flag and its
        //  branch are gone rather than left standing as a path nothing walks.
        FxSectionStackView (ErraSynthAudioProcessor& proc, Accent accent,
                            const std::string& gatePrefix)
            : EngineView (proc, accent),
              gatePrefix_ (gatePrefix)
        {
            setCaptionVisible (false);
            setIdleTip ("This effect's three bands, from their own settings");
            buildBands();
            syncFromEngine();
        }

        // The whole picture is draggable and the grab decides what moves: the
        // press picks the band whose handle is nearest, and the travel then
        // moves that band's corner and its gain. That is vital's own EQ gesture -
        // it remembers the band it caught and drags it
        // (equalizer_response.cpp:371-385) - minus the separate band selector
        // vital needs, because the grid beside this picture already reaches
        // every one of these parameters by name.
        void setEditable (bool on) override
        {
            EngineView::setEditable (on);
            setIdleTip (on ? "Band shape - drag sideways for the corner, up and down for"
                             " gain, wheel for Q. A band with its MODE switch on has no"
                             " gain, so its handle moves sideways only."
                           : "The bands, from their own settings");
        }

        //  One handle per band, at its gain parameter's own height.
        //
        //  This used to put the handle on the drawn curve (`curveDbAt`), which
        //  reads well until a band's switch is thrown: with HIGH MODE on the
        //  band stops being a shelf and becomes a high-pass, and `bandDb` then
        //  returns a curve that does not contain gain at all - a 12dB high-pass
        //  has nothing for a gain to lift. So the vertical drag moved `gain`,
        //  the curve did not move, and a handle pinned to the curve could not
        //  move either: the hand dragged and the dot sat there. The gesture and
        //  the picture disagreed about whether anything was happening.
        //
        //  At the gain's own height the three agree: the vertical axis of this
        //  picture *is* the gain (the window comes from the gain parameters, see
        //  DbWindow::gain), the drag edits that same gain, and the dot travels
        //  with the hand in every state - including the switched ones, where it
        //  moves and the curve deliberately does not, which is the honest
        //  picture of "this number no longer shapes the line". vital draws its
        //  own handles this way (equalizer_response.cpp:414-417).
        //
        //  The cost, and it is deliberate: for a shelf the handle now floats
        //  half the lift above the curve it produces, because a shelf's corner
        //  is by definition the point where it has reached half its gain - 9dB
        //  of lift puts the dot 4.5dB clear. A handle that names a parameter is
        //  drawn at the parameter, not at one of the arbitrarily many points on
        //  a curve that parameter happens to make.
        //
        //  A mode-switched band is the one exception, and it has to be: there the
        //  gain parameter stops reaching anything - the engine's high-pass,
        //  notch and low-pass are built without a gain input - so the handle is
        //  drawn on unity and is given no vertical axis at all. See the `dead`
        //  test below.
        //
        //  Sorted by band and not by position: the three are the EQ's LOW / MID
        //  / HIGH in the grid's own order, and a hand that grabs the middle dot
        //  means the middle band.
        void rebuildGrabs() override
        {
            //  Off is no dots. The three curves are still drawn - thin, under
            //  the word - because a switched-out EQ still has a shape worth
            //  reading, but there is nothing to pull: the pedal is not running,
            //  so a handle would be an invitation to edit a value nothing is
            //  listening to. Asked here rather than at the draw site so the
            //  picture and the hit test cannot disagree. Same rule as the
            //  distortion's corner and the chorus band's dot.
            if (! editable() || ! shown_.on || plot_.getWidth() < 8.0f)
            {
                setGrabs ({});
                return;
            }

            std::vector<Grab> out;
            out.reserve (shown_.bands.size());

            for (size_t i = 0; i < shown_.bands.size() && i < bands_.size(); ++i)
            {
                const BandSettings& bs = shown_.bands[i];
                const Band& b = bands_[i];

                Grab gr;
                //  A band whose MODE switch is on is no longer a shelf, and gain
                //  has nothing to lift: the engine's three switched filters take
                //  `eq_*_cutoff` and `eq_*_resonance` and are never given
                //  `eq_*_gain` (equalizer_module.cpp, init: the gain is plugged
                //  into the three shelving filters only, lines 92/98/109), and
                //  bandDb below draws the same curve for any gain. So the handle
                //  loses its vertical axis and its dot sits on unity - where a
                //  band with no gain belongs. Until this was done a vertical drag
                //  moved a dot that nothing was listening to, which is what erra
                //  reported: "the point says gain but the line does not move".
                const bool dead = bs.hasMode && bs.mode;
                gr.at = { fxview::xForHz (plot_, (double) bs.hz()),
                          fxview::yForDb (plot_, dead ? 0.0 : (double) bs.gain, window_) };
                gr.axes = { b.prefix + "cutoff", dead ? std::string() : b.prefix + "gain" };
                gr.reset = b.prefix + "cutoff";
                // The band's own word, so a hover names the one under the hand
                // rather than three identical "cutoff"s.
                gr.what = b.prefix == "eq_band_" ? "MID band"
                        : (b.prefix == "eq_low_" ? "LOW band" : "HIGH band");
                out.push_back (std::move (gr));
            }

            setGrabs (std::move (out));
        }

        bool moveGrab (int h, juce::Point<int> delta) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;

            // The band under the hand borrows both axes: sideways its corner,
            // up and down its gain. `gain` is the vertical axis here rather than
            // the second knob some other picture reads, because that is what a
            // band handle means - except on a mode-switched band, whose grab was
            // built with an empty second axis and which therefore moves its
            // corner and nothing else (fxdrag::apply skips an empty name).
            if (! fxdrag::apply (grabs()[(size_t) h].axes, delta, plot_, proc_))
                return false;

            // The gesture, not only its outcome: a drag that changed nothing and
            // a drag that never arrived look the same from outside, and the
            // arithmetic is only checkable against the travel the app measured.
            if (moddrag::traceEnabled())
            {
                const float w = juce::jmax (1.0f, plot_.getWidth());
                const float hh = juce::jmax (1.0f, plot_.getHeight());
                const std::string& p = grabs()[(size_t) h].reset;
                moddrag::trace ("stackdrag  " + juce::String ("eq")
                                + "  band " + juce::String (h)
                                + "  dx " + juce::String (delta.x)
                                + "  dy " + juce::String (delta.y)
                                + "  w " + juce::String ((int) w)
                                + "  h " + juce::String ((int) hh)
                                + "  cutoff " + juce::String (engineRawValue (proc_, p), 2)
                                + "  gain " + juce::String (engineRawValue (proc_, p.substr (0, p.size() - 6) + "gain"), 3));
            }

            return true;
        }

        //  The band's Q, on the wheel. There is no dot for it: a bell's width is
        //  the shape of the curve rather than a place on it, which is why the
        //  old grid had to carry it as a knob. 0.02 a notch across a 0..1
        //  parameter is fifty notches end to end - the same order as a dial's
        //  travel, so it is adjustable rather than only nudgeable.
        bool wheelGrab (int h, int steps) override
        {
            if (h < 0 || h >= (int) bands_.size() || ! bands_[(size_t) h].hasReso)
                return false;

            if (! fxview::nudge (proc_, bands_[(size_t) h].prefix + "resonance",
                                 (float) steps * 0.02f))
                return false;

            syncFromEngine();
            return true;
        }

        juce::String handleTip (int h) override
        {
            return (h >= 0 && h < (int) bands_.size() && bands_[(size_t) h].hasReso)
                     ? juce::String ("wheel for Q")
                     : juce::String();
        }

        void syncFromEngine() override
        {
            const Settings s = read();

            // One line per band, published before the early return so a test can
            // read every number the curve is drawn from on every tick.
            if (moddrag::traceEnabled() && isShowing())
                for (size_t i = 0; i < s.bands.size(); ++i)
                    moddrag::trace ("fxstack  " + juce::String ("eq")
                                    + "  band " + juce::String ((int) i)
                                    + "  hz " + juce::String (s.bands[i].hz(), 2)
                                    + "  gain " + juce::String (s.bands[i].gain, 3)
                                    + "  mode " + juce::String (s.bands[i].mode ? 1 : 0)
                                    + "  reso " + juce::String (s.bands[i].reso, 4)
                                    + "  on " + juce::String (s.on ? 1 : 0));

            //  The curve only has to be rebuilt when a band moved; the signal
            //  behind it moves on every tick regardless, so the spectrum is
            //  asked before the early return rather than after it.
            const bool moved = ! s.sameAs (shown_);

            if (moved)
            {
                shown_ = s;
                rebuildGrabs();
                repaint();
            }

            //  The pedal's own on/off is deliberately *not* in this condition:
            //  bypassed is exactly when a player looks at the spectrum to decide
            //  whether the pedal is worth switching in, and the master bus keeps
            //  running either way. See the note on this picture's backdrop.
            if (spectrum_.update (proc_, isShowing() && plot_.getWidth() >= kDetailMinWidth,
                                  "eqspec"))
                repaint();
        }

        //  ---- the signal behind the curve -----------------------------------
        //
        //  An EQ is the one picture on this page where the shape on screen and
        //  the sound in the room are the same quantity, so the master bus is
        //  drawn faintly behind it and a band can be pulled onto the bump it is
        //  meant to sit on instead of onto where its own numbers say.
        //
        //  The transform is fxview::SpectrumScope - one implementation, shared
        //  with the F.FX pedal - and every number behind it (8192/13, 256
        //  columns, the 48k-not-96k sample rate, the two-ended ballistics) is
        //  commented there. What is decided here is only when to ask.
        //
        //  Silence draws nothing, as everywhere else in this UI: the columns
        //  decay to zero and the loop stops repainting when the last one goes
        //  out.

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 8.0f || r.getHeight() < 8.0f)
                return;

            // The same decade grid every other frequency picture on this page is
            // read against, so the band means one thing here. The 0dB line is
            // deliberately *not* the same one: this picture is a gain curve, so
            // it is read in its own window and unity is the middle line - see
            // fxview::DbWindow::gain, and window_ for where the range comes from.
            //
            //  The grid stops eleven pixels short of the bottom, because that
            //  strip is where the decades are named. Three unlabelled uprights
            //  are three lines; a corner cannot be read off them without
            //  counting decades, which is exactly what an EQ is not.
            const float axisY = r.getBottom() - 11.0f;

            //  The card's copy is the pedal's symbol, not its reading: 83px of
            //  curve, fill and unity. Everything that *names* something - the
            //  three decades, the band words with their gains - belongs to the
            //  detail band, and at 83 it was what made the small copy look like
            //  a smudge: three 8.5pt words stacked into a 78px picture, above
            //  three unlabelled uprights that say nothing but "there was an
            //  axis". See kDetailMinWidth for where the line is.
            const bool detail = r.getWidth() >= kDetailMinWidth;

            //  First, so the grid and the curve are read on top of it: the
            //  signal is context for the shape, not another shape.
            spectrum_.draw (g, r, axisY, accent_.base);

            //  Unity survives into the card: it is the line the curve's shape is
            //  read against, and a copy without it says nothing at all.
            g.setColour (osui::kBody.withAlpha (0.35f));
            g.drawHorizontalLine ((int) fxview::yForDb (r, 0.0, window_), r.getX(), r.getRight());

            if (detail)
            {
                g.setColour (osui::kBody.withAlpha (0.18f));
                for (double hz = 100.0; hz < fxview::kFMax; hz *= 10.0)
                    g.drawVerticalLine ((int) fxview::xForHz (r, hz), r.getY(), axisY);

                static const char* words[] = { "100", "1k", "10k" };
                g.setColour (osui::kOffText.withAlpha (0.85f));
                g.setFont (osui::labelFont (8.0f));
                for (int i = 0; i < 3; ++i)
                {
                    const double hz = i == 0 ? 100.0 : (i == 1 ? 1000.0 : 10000.0);
                    g.drawText (words[i],
                                juce::Rectangle<float> (fxview::xForHz (r, hz) - 15.0f,
                                                        axisY + 1.0f, 30.0f, 10.0f),
                                juce::Justification::centred, false);
                }
            }

            const juce::Path p = buildCurve (r, shown_, window_);

            if (! shown_.on)
            {
                fxview::drawBypassed (g, r);
                g.setColour (accent_.base.withAlpha (0.75f));
                g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));

                // No dots: rebuildGrabs clears them while the pedal is off, so
                // this branch has nothing to hide. The words stay on the detail
                // band - a band's name and gain are still true switched out, and
                // they are what the three lines are told apart by - and are left
                // off the card, which has no room for three of them either way.
                if (detail)
                    drawBandLabels (g, r);
                return;
            }

            juce::Path filled (p);
            filled.lineTo (r.getRight(), fxview::yForDb (r, window_.bottom, window_));
            filled.lineTo (r.getX(), fxview::yForDb (r, window_.bottom, window_));
            filled.closeSubPath();

            //  0.22 rather than the 0.14 the filter pictures use: this curve is
            //  read against a window only +/-15dB tall, so the area under it is
            //  a third of the height a filter's band fills, and at 0.14 the fill
            //  was the same colour as the panel.
            g.setColour (accent_.base.withAlpha (neu::areaAlpha (0.22f)));
            g.fillPath (filled);
            g.setColour (accent_.base.withAlpha (0.28f));
            g.strokePath (p, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));

            // A handle per band, at its corner and at the gain its knob holds, so
            // the marker and the number cannot come apart. Same dot as the other
            // eight pictures, and the one under the hand is the one drawn lit.
            //  The card's copy has none to draw - buildView(false) never makes
            //  it editable, so rebuildGrabs leaves its list empty - and it takes
            //  no labels either, which is the point of the width test above.
            for (int i = 0; i < (int) grabs().size(); ++i)
                fxview::drawHandle (g, grabs()[(size_t) i].at, accent_.base, hovered() == i);

            if (detail)
                drawBandLabels (g, r);
        }

        //  The spectrum itself. Geometry only - the numbers were computed on the
        //  tick (updateSpectrum), so a repaint for any other reason draws the
        //  same frame rather than a new transform.
        //
        //  The shape - area fill, gradient, one-pixel top edge - lives in
        //  fxview::SpectrumScope::draw, with the note about why it is a filled
        //  shape and not 56 bars (a bar on a log axis is 1.37 octaves wide at
        //  20Hz, so it often contains no bin at all and a saw reads as a comb
        //  with holes).

        //  What each dot is. Three identical rings say "there are three bands"
        //  and nothing else - not which one is under the hand, not what it is
        //  set to. The band's own word, its corner and its gain, beside the dot:
        //  the name the drawer shows and the number the knob holds, on the
        //  picture, so the closed band reads without opening anything.
        void drawBandLabels (juce::Graphics& g, juce::Rectangle<float> r)
        {
            if (shown_.bands.empty())
                return;

            g.setFont (osui::labelFont (8.5f));

            const int n = juce::jmin ((int) shown_.bands.size(), (int) bands_.size());
            for (int i = 0; i < n; ++i)
            {
                const BandSettings& bs = shown_.bands[(size_t) i];
                //  Placed from the band's own numbers, not from grabs: the dots
                //  are cleared while the pedal is off, and the word above a band
                //  is still true then - it is what tells the three lines apart.
                //  Same arithmetic rebuildGrabs uses for the dot, so the two sit
                //  on one point in either state - including on unity when the
                //  band's MODE switch has taken its gain away (see rebuildGrabs).
                const bool dead = bs.hasMode && bs.mode;
                const juce::Point<float> at = { fxview::xForHz (r, (double) bs.hz()),
                                                fxview::yForDb (r, dead ? 0.0 : (double) bs.gain,
                                                                window_) };

                const char* name = bands_[(size_t) i].prefix == "eq_band_" ? "MID"
                                 : (bands_[(size_t) i].prefix == "eq_low_" ? "LOW" : "HIGH");

                const int db = juce::roundToInt (bs.gain);
                //  The word and the number only. The corner is already the dot's
                //  x - the decade labels underneath say what that x means - and
                //  three labels carrying a frequency each would overlap at the
                //  100-200px the bands sit apart on a 632px picture.
                //
                //  A mode-switched band prints "--" instead of a number: the knob
                //  still holds a value, but no gain reaches either the sound or
                //  the line, and a number sitting there would be a reading of
                //  something that is not happening.
                const juce::String text = dead
                    ? juce::String (name) + "  --"
                    : juce::String (name) + "  "
                        + (db > 0 ? "+" : "") + juce::String (db) + "dB";

                const float w = 54.0f, h = 11.0f;
                const float x = juce::jlimit (r.getX() + 1.0f,
                                              juce::jmax (r.getX() + 1.0f, r.getRight() - w - 1.0f),
                                              at.x - w * 0.5f);

                //  On the side the curve is not. The dot sits on the line now, so
                //  the side is decided by which half of the window it is in: a
                //  band above unity takes its label above the line, one below
                //  takes it underneath.
                float y = at.y <= r.getCentreY() ? at.y - h - 6.0f : at.y + 7.0f;
                if (y < r.getY() + 1.0f)
                    y = at.y + 7.0f;
                if (y + h > r.getBottom() - 12.0f)
                    y = at.y - h - 6.0f;

                g.setColour (accent_.tip.withAlpha (hovered() == i ? 1.0f : 0.85f));
                g.drawText (text, juce::Rectangle<float> (x, y, w, h),
                            juce::Justification::centred, false);
            }
        }

    private:
        // One band of the stack. `prefix` is a whole parameter prefix and not a
        // suffix: a band carries four parameters and the three bands of an EQ are
        // three unrelated names, so there is nothing for a suffix to hang off.
        // `lowSide` says which shelf the mode switch replaces, `middle` marks the
        // band whose switch is a notch.
        struct Band
        {
            std::string prefix;
            bool lowSide = true;
            bool middle = false;
            // Whether the engine has these two at all. Asked once, where the
            // stack is built: it is a property of the name.
            bool hasReso = false;
            bool hasMode = false;
        };

        struct BandSettings
        {
            float note = 60.0f;      // the corner, as the MIDI note the engine uses
            float gain = 0.0f;
            float reso = 0.0f;
            bool mode = false;
            bool hasMode = false;
            bool lowSide = true;
            bool middle = false;

            float hz() const
            {
                return (float) (8.175798915643707 * std::pow (2.0, (double) note / 12.0));
            }

            bool sameAs (const BandSettings& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-3f; };
                return near (note, o.note) && near (gain, o.gain) && near (reso, o.reso)
                    && mode == o.mode;
            }
        };

        struct Settings
        {
            std::vector<BandSettings> bands;
            bool on = true;

            bool sameAs (const Settings& o) const
            {
                if (on != o.on || bands.size() != o.bands.size())
                    return false;
                for (size_t i = 0; i < bands.size(); ++i)
                    if (! bands[i].sameAs (o.bands[i]))
                        return false;
                return true;
            }
        };

        void buildBands()
        {
            auto add = [this] (const char* prefix, bool lowSide, bool middle)
            {
                Band b;
                b.prefix  = prefix;
                b.lowSide = lowSide;
                b.middle  = middle;
                b.hasReso = detailsFor (b.prefix + "resonance") != nullptr;
                b.hasMode = detailsFor (b.prefix + "mode") != nullptr;

                // The picture's level window comes from the parameters it draws
                // rather than from the page. An EQ band's gain is +/-15dB
                // (digital_svf.h:29-30); the window wide enough to hold a
                // filter's stop band would have to spend 72dB on either, which
                // drew the bands as flat lines. Asked here because this is where
                // the names are, and asked of *every* band so the three bands of
                // one pedal share one scale - a picture whose bands were each
                // drawn in their own window would make the same +6dB look like
                // two different amounts.
                if (const auto* d = detailsFor (b.prefix + "gain"))
                {
                    gainMin_ = juce::jmin (gainMin_, (double) d->min);
                    gainMax_ = juce::jmax (gainMax_, (double) d->max);
                }

                bands_.push_back (b);
            };

            add ("eq_low_",  true,  false);
            add ("eq_band_", true,  true);
            add ("eq_high_", false, false);

            window_ = fxview::DbWindow::gain (gainMin_, gainMax_);
        }

        Settings read() const
        {
            Settings s;
            s.on = fxview::running (proc_, gatePrefix_);

            for (const Band& b : bands_)
            {
                BandSettings bs;
                bs.note    = fxview::liveValue (proc_, gatePrefix_, b.prefix + "cutoff");
                bs.gain    = fxview::liveValue (proc_, gatePrefix_, b.prefix + "gain");
                bs.lowSide = b.lowSide;
                bs.middle  = b.middle;
                bs.hasMode = b.hasMode;

                // Driven while the effect runs, the knob's own value while it
                // does not - fxview::liveValue's reasoning, and the reason
                // gatePrefix_ is an argument at all.
                if (b.hasReso)
                    bs.reso = juce::jlimit (0.0f, 1.0f,
                                            fxview::liveValue (proc_, gatePrefix_, b.prefix + "resonance"));

                // A switch is picked, not swept, so it stays raw.
                bs.mode = b.hasMode && engineRawValue (proc_, b.prefix + "mode") >= 0.5f;
                s.bands.push_back (bs);
            }
            return s;
        }

        static double bandDb (const BandSettings& bs, double hz)
        {
            const double w = hz / juce::jmax (1.0, (double) bs.hz());

            //  The band's Q, off the engine's own map rather than a straight
            //  line: all three bands plug `eq_*_resonance` into
            //  DigitalSvf::kResonance - six times, once per shelf and once per
            //  switched filter (equalizer_module.cpp:87, 92, 98, 104, 109, 114) -
            //  and DigitalSvf interpolates its bounds by the *cube* of the
            //  percent (digital_svf.cpp:234-235) between its own defaults, 0.5
            //  and 16 (digital_svf.h:26-27). Nothing calls setResonanceBounds,
            //  so the map is
            //
            //      Q = 0.5 + 15.5 r^3
            //
            //  This was `0.5 + 9.5 r`, linear and topping out at 10. At the
            //  default reso (0.3163) that drew Q 3.51 where the engine runs
            //  0.99 - three and a half times too resonant - so the +11dB bump
            //  the picture showed at a high-pass corner is +1.2dB in the sound.
            //  The MID band was off too, by a smaller factor: its default
            //  (0.4473) drew Q 4.75 against the engine's 1.89, two and a half
            //  times. The two lines cross at r = 0.78, which is why it looked
            //  plausible at the top of the dial and was wrong everywhere a user
            //  actually leaves it.
            //
            //  Only two paths read it: the MID bell (peakDb) and the switched
            //  filters below. A shelf has no Q - shelfDb takes none - so nothing
            //  about a plain LOW/HIGH shelf moves when this changes.
            const double q = 0.5 + (double) bs.reso * (double) bs.reso
                                 * (double) bs.reso * 15.5;

            // The switch is on: the band stops being a shelf and becomes the
            // filter vital hangs that switch on. The gain is not folded in - a
            // 12dB high-pass has nothing for a gain to lift - and a notch is
            // floored so its depth reads as a notch rather than as the bottom of
            // the window.
            if (bs.hasMode && bs.mode)
            {
                if (bs.middle)
                    return juce::jmax (-30.0, filterdraw::magnitudeDb (filterdraw::Kind::notch, w, q, 1));
                return filterdraw::magnitudeDb (bs.lowSide ? filterdraw::Kind::high
                                                           : filterdraw::Kind::low, w, q, 1);
            }

            if (bs.middle)
                return filterdraw::peakDb (w, (double) bs.gain, q);

            // Half the gain twice: twice the slope of a single first-order
            // corner, and the plateau still lands exactly on the knob.
            return 2.0 * filterdraw::shelfDb (bs.lowSide, w, (double) bs.gain * 0.5);
        }

        //  What the whole stack sums to at one frequency: where the drawn curve
        //  actually is. buildCurve walks it, and it is the only reader - the
        //  handles sit at their gain parameters instead, deliberately, so that
        //  the dot still travels when a band's switch takes gain out of the
        //  curve (see rebuildGrabs).
        static double curveDbAt (const Settings& s, double hz)
        {
            double db = 0.0;
            for (const BandSettings& bs : s.bands)
                db += bandDb (bs, hz);
            return db;
        }

        static juce::Path buildCurve (juce::Rectangle<float> r, const Settings& s,
                                      fxview::DbWindow window)
        {
            juce::Path p;
            const int steps = juce::jmax (32, (int) r.getWidth());
            for (int i = 0; i <= steps; ++i)
            {
                const double t = (double) i / (double) steps;
                const double hz = fxview::kFMin * std::pow (fxview::kFMax / fxview::kFMin, t);

                const double db = curveDbAt (s, hz);

                const float x = fxview::xForHz (r, hz);
                const float y = fxview::yForDb (r, db, window);
                if (i == 0)
                    p.startNewSubPath (x, y);
                else
                    p.lineTo (x, y);
            }
            return p;
        }

        std::string gatePrefix_;
        std::vector<Band> bands_;
        Settings shown_;

        // The level window this picture is drawn in, from the bands' own gain
        // parameters (buildBands) - see fxview::DbWindow::gain for why a gain
        // picture cannot use the page's filter window.
        double gainMin_ = 0.0;
        double gainMax_ = 0.0;
        fxview::DbWindow window_;

        // ---- the spectrum behind the curve ----------------------------------
        //  The transform and its numbers are fxview::SpectrumScope's; this
        //  picture only owns one of them, and asks it once a tick.
        fxview::SpectrumScope spectrum_;

        //  Where the detail band stops and the card's copy begins. The card is
        //  89x84 and its plot comes out 83 across; the detail band is 956 (721
        //  at SIZE 75%). 200 is neither - it is the gap between them, and it
        //  holds at every size the editor offers.
        //
        //  Everything this picture does that needs room is decided by this one
        //  number: a 256-column spectrum at 83 would be 0.3px a column (only
        //  the transform would be spent, see SpectrumScope::kMinWidth for the
        //  same line drawn from that side), the decade names would be three
        //  8.5pt words in an 83px row, and the three band labels stacked into a
        //  78px height read as a smear rather than as three readings. So the
        //  card draws the curve, its fill and unity; the detail band draws the
        //  axis, the labels and the spectrum.
        static constexpr float kDetailMinWidth = fxview::SpectrumScope::kMinWidth;
    };

    // ---- the delay, drawn as the thing it is --------------------------------
    //
    //  What this pedal used to draw: the magnitude of the one-pole filter that
    //  sits inside its feedback path, borrowed from the filter band's picture.
    //  That is a curve of the filter on the way *into* the repeats, and it says
    //  nothing about the repeats - which is the whole effect. Nine of this
    //  pedal's eleven controls write numbers the borrowed curve never showed:
    //  the two delay times, the feedback, the style.
    //
    //  What it draws now is the timeline. Time runs across to the engine's own
    //  ceiling (DelayModule::kMaxDelayTime, 4 s), the input arrives at the left
    //  edge, and every repeat stands where it arrives - one period apart, each
    //  one shorter than the last by the feedback. Two taps are drawn because
    //  three of the four styles have two delay lines (delay.cpp:71-92):
    //  Stereo gives the aux line the right channel, PingPong gives it the right
    //  channel and pins that channel's feedback to 1, MidPingPong makes the
    //  left channel the *sum* of the two. Mono has no second line, so the
    //  picture leaves the second upright out rather than drawing a tap that
    //  does nothing.
    //
    //  The axis is logarithmic, because the parameter is. `delay_frequency` is
    //  log2(Hz) from -2 to 9 (synth_parameters.cpp:67), which is a period of
    //  4 s down to 2 ms - eleven octaves - and a linear axis would put every
    //  usable setting in the leftmost 15 pixels. The cost is that repeats are
    //  not evenly spaced on screen; the decade grid is drawn so the narrowing
    //  is read as an axis and not as a mistake.
    class FxDelayView : public EngineView
    {
    public:
        FxDelayView (ErraSynthAudioProcessor& proc, Accent accent, const std::string& gatePrefix)
            : EngineView (proc, accent), gatePrefix_ (gatePrefix)
        {
            setCaptionVisible (false);
            setIdleTip ("The repeats this delay makes, from its own times and feedback");
            syncFromEngine();
        }

        void setEditable (bool on) override
        {
            EngineView::setEditable (on);
            setIdleTip (on ? "Drag a tap sideways for its time, the dot on the tail up and"
                             " down for the feedback"
                           : "The repeats this delay makes, from its own times and feedback");
        }

        //  ---- the head row: five lists, on the picture ------------------------
        //
        //  This pedal's drawer had eleven cells, five of them lists: `sync`
        //  (free / tempo / dotted / triplets), `tempo` (a division), the same
        //  pair again for the second tap, and `style`. A list is the one thing a
        //  picture cannot show, which is why they lived in the grid - and the
        //  grid charged the picture 238px of width for the privilege (measured:
        //  drawer 552 with them, 314 without).
        //
        //  They are on the picture now, in 16px taken off the top of the plot.
        //  The row costs 16 of the picture's 131 vertical pixels; the strip it
        //  sits in used to hold the readout ("250 ms  PING PONG") as
        //  unclickable text, so no information moved out of the drawing.
        //
        //  Two rules, both from the engine rather than from taste:
        //
        //  - A division chip exists only while its tap is synced. In free mode
        //    the time is a continuous frequency, which the picture already edits
        //    by dragging the tap; offering a list of divisions there would be
        //    offering something the mode does not read.
        //  - Picking a division while the tap is free switches that tap to
        //    Tempo. Choosing "1/8" and hearing nothing change is the kind of
        //    control that teaches a hand to stop using it.
        //
        //  ★ The labels for `tempo` come from the table indexed by the *value*
        //  (min is 4, not 0 - the delay's range starts at "4/1"). The drawer's
        //  generic dropdown indexes it from zero and has been showing
        //  Freeze/32-1/.../1-4 for values 4..12; the chips read it the way the
        //  engine does, so a delay that says 1/8 now says 1/8.
        void resized() override
        {
            EngineView::resized();          // lays out plot_, calls rebuildGrabs

            //  Only the band's copy gets a head row: the card's copy is 89px
            //  wide, where a chip would be most of the picture. Same rule as the
            //  distortion's.
            header_ = {};
            if (editable())
            {
                header_ = plot_.removeFromTop (kHeaderH);
                layoutChips();
                rebuildGrabs();             // the taps stand on a shorter plot now

                //  Proved from inside, because this machine's mouse injection
                //  has not reached the app's components since 2026-11-15: that
                //  each chip answers for its own centre, and that picking a
                //  division while the tap is free really does switch it to
                //  Tempo. The second one is a side effect - exactly the kind
                //  that goes quietly missing.
                if (! selftest_ && std::getenv ("ERRA_FX_SELFTEST") != nullptr
                    && ! chips_.empty())
                {
                    selftest_ = true;

                    int hits = 0, live = 0;
                    for (int i = 0; i < (int) chips_.size(); ++i)
                    {
                        if (! chips_[(size_t) i].param.empty())
                            ++live;
                        if (chipAt (chips_[(size_t) i].box.getCentre()) == i)
                            ++hits;
                    }

                    proc_.setControlValue (gatePrefix_ + "sync", (vital::mono_float) 0);
                    syncFromEngine();
                    applyChoice (gatePrefix_ + "tempo", 9);     // 1/8
                    const int syncNow  = juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "sync"));
                    const int tempoNow = juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "tempo"));
                    syncFromEngine();

                    //  The row's *shape* is a function of two of these chips:
                    //  `style` decides whether the AUX pair exists at all, and
                    //  `sync` decides whether the second chip is a division or a
                    //  time. So a choice is not done when the value is written -
                    //  it is done when the row has been laid out again, and that
                    //  is what this second half proves. Measured before the fix:
                    //  the parameter read STEREO while the row still said MONO
                    //  and still had three boxes, until the window was resized.
                    const int styleBefore = juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "style"));
                    const int chipsBefore = (int) chips_.size();
                    applyChoice (gatePrefix_ + "style", 1);           // MONO -> STEREO
                    const int chipsStereo = (int) chips_.size();
                    int live2 = 0, hits2 = 0;
                    for (int i = 0; i < (int) chips_.size(); ++i)
                    {
                        if (! chips_[(size_t) i].param.empty())
                            ++live2;
                        if (chipAt (chips_[(size_t) i].box.getCentre()) == i)
                            ++hits2;
                    }
                    applyChoice (gatePrefix_ + "style", styleBefore);  // put it back

                    moddrag::trace ("delychips  chips " + juce::String ((int) chips_.size())
                                    + "  live " + juce::String (live)
                                    + "  hits " + juce::String (hits)
                                    + "  free+1/8 -> sync " + juce::String (syncNow)
                                    + " tempo " + juce::String (tempoNow)
                                    + "  stereo " + juce::String (chipsBefore)
                                    + "->" + juce::String (chipsStereo)
                                    + " live " + juce::String (live2)
                                    + " hits " + juce::String (hits2));
                }
            }
        }

        //  A press on a chip is the chip's; anything else is the picture's.
        void mouseDown (const juce::MouseEvent& e) override
        {
            const int i = chipAt (e.position.toFloat());
            if (i >= 0)
            {
                openList (chips_[(size_t) i].param, chips_[(size_t) i].box);
                return;
            }

            EngineView::mouseDown (e);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            EngineView::mouseMove (e);

            const int i = chipAt (e.position.toFloat());
            if (i != hot_)
            {
                hot_ = i;
                repaint (header_.toNearestInt());
            }

            if (i >= 0)
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void mouseExit (const juce::MouseEvent& e) override
        {
            EngineView::mouseExit (e);

            if (hot_ >= 0)
            {
                hot_ = -1;
                repaint (header_.toNearestInt());
            }
        }

        //  A chip is a control, so a modulator dragged onto it lands on the
        //  parameter it names - the same contract the cells it replaces had.
        std::string destinationAt (juce::Point<int> pos) const override
        {
            const int i = chipAt (pos.toFloat());
            return i >= 0 ? chips_[(size_t) i].param : EngineView::destinationAt (pos);
        }

        // ---- the three handles ----------------------------------------------
        //
        //  The two taps, at the foot of the plot where their uprights meet the
        //  axis, and the feedback on the tail's second repeat. The taps carry
        //  their time value horizontally; the feedback dot is vertical only,
        //  because the horizontal position of a repeat is its time and moving
        //  that with a vertical gesture would be two parameters on one axis.
        void rebuildGrabs() override
        {
            if (! editable() || plot_.getWidth() < 60.0f || plot_.getHeight() < 30.0f)
            {
                setGrabs ({});
                return;
            }

            const float foot = plot_.getBottom();
            std::vector<Grab> out;

            //  Kept inside the frame. A 1.4 s delay has its tap at 86% of the
            //  axis and a 3 s one at 95%, where half of a 9px dot is off the
            //  edge and cannot be caught - the value is still the value, the
            //  handle just cannot leave the picture.
            const auto inside = [&] (float x)
            {
                return juce::jlimit (plot_.getX() + 6.0f, plot_.getRight() - 6.0f, x);
            };

            const std::string mainName = gatePrefix_ + "frequency";
            out.push_back (Grab { { inside (xFor (plot_, shown_.period)), foot },
                                  fxdrag::Axes { mainName, std::string() },
                                  mainName, "time" });

            if (shown_.usesAux())
            {
                const std::string auxName = gatePrefix_ + "aux_frequency";
                out.push_back (Grab { { inside (xFor (plot_, shown_.periodAux)), foot - 13.0f },
                                      fxdrag::Axes { auxName, std::string() },
                                      auxName, "aux time" });
            }

            //  The tail's second repeat, which is the one place the feedback is
            //  legible as a height: the first repeat is always full height, and
            //  by the third the drop may already be past the floor.
            const float second = shown_.period * 2.0f;
            if (second >= kMinPeriod && second <= kMaxPeriod)
            {
                const float h = juce::jlimit (0.06f, 1.0f, std::abs (shown_.feedback));
                const std::string fbName = gatePrefix_ + "feedback";
                out.push_back (Grab { { inside (xFor (plot_, second)),
                                        plot_.getBottom() - plot_.getHeight() * kTailFraction * h },
                                      fxdrag::Axes { std::string(), fbName },
                                      fbName, "feedback" });
            }

            setGrabs (std::move (out));
        }

        bool moveGrab (int h, juce::Point<int> delta) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;
            return fxdrag::apply (grabs()[(size_t) h].axes, delta, plot_, proc_);
        }

        void syncFromEngine() override
        {
            const Settings s = read();

            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxdelay  main " + juce::String (s.period, 4)
                                + "  aux " + juce::String (s.periodAux, 4)
                                + "  fb " + juce::String (s.feedback, 3)
                                + "  damp " + juce::String (s.damping, 3)
                                + "  style " + juce::String (s.style)
                                + "  running " + juce::String (s.running ? 1 : 0));

            if (s.sameAs (shown_))
            {
                //  A patch load can change the row's shape without changing
                //  anything this view draws on the plot, so the early return is
                //  not allowed to skip the check. See RowKey.
                if (! header_.isEmpty() && shapeKey() != rowKey_)
                    layoutChips();
                return;
            }
            shown_ = s;

            //  The row exists in two other events besides `resized()` - a chip's
            //  own choice and a patch (or control-port) write - and neither of
            //  them resizes anything, so the shape key is what rebuilds it.
            //  Measured 2026-11-17 before this: writing `delay_style = 1` left
            //  the row saying MONO with three hit boxes for a six-chip row, and
            //  `chipAt` answers by box, so a click landed on the neighbour.
            if (! header_.isEmpty() && shapeKey() != rowKey_)
                layoutChips();

            rebuildGrabs();
            repaint();
        }

        //  What the row's geometry is a function of, and nothing else: each tap's
        //  sync mode (a free tap shows a time reading where a synced one shows a
        //  division), the two division *names* (a chip's width is its word), and
        //  the style (which decides whether the AUX pair exists at all). The
        //  times themselves, the feedback and the filter are drawn on the plot,
        //  so a modulated delay time must not trigger a re-layout at 30Hz.
        struct RowKey
        {
            int sync = -1, auxSync = -1, tempo = -1, auxTempo = -1, style = -1, aux = -1;

            bool operator!= (const RowKey& o) const
            {
                return sync != o.sync || auxSync != o.auxSync || tempo != o.tempo
                    || auxTempo != o.auxTempo || style != o.style || aux != o.aux;
            }
        };

        RowKey shapeKey() const
        {
            RowKey k;
            k.sync     = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "sync")));
            k.auxSync  = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "aux_sync")));
            k.tempo    = juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "tempo"));
            k.auxTempo = juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "aux_tempo"));
            k.style    = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "style")));
            k.aux      = shown_.usesAux() ? 1 : 0;
            return k;
        }

    protected:
        //  The engine's own window: 4 s is kMaxDelayTime, and 2 ms is what
        //  delay_frequency's top of range (512 Hz) is worth at 44.1 kHz.
        static constexpr float kMinPeriod = 0.002f;
        static constexpr float kMaxPeriod = 4.0f;

        //  How much of the plot the first repeat fills. The rest is left for the
        //  tap labels and for the stems to keep their heads off the edge.
        static constexpr float kTailFraction = 0.82f;

        static float xFor (juce::Rectangle<float> r, float period)
        {
            const double t = std::log2 (juce::jlimit (kMinPeriod, kMaxPeriod, period)
                                        / kMinPeriod)
                           / std::log2 (kMaxPeriod / kMinPeriod);
            return r.getX() + r.getWidth() * (float) t;
        }

        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 60.0f || r.getHeight() < 30.0f)
                return;

            const float baseY = r.getBottom();
            const float tailH = r.getHeight() * kTailFraction;
            const float alpha = shown_.running ? 1.0f : 0.45f;

            // ---- the axis ---------------------------------------------------
            //  A line per power of two, but only where there is room for one:
            //  the same picture is 280px in this band and 89px on the card, and
            //  eleven lines in 89 pixels is a grey smear rather than an axis.
            //  The decade lines are the last to go, because they are the ones a
            //  reader can name.
            const float spacing = xFor (r, kMinPeriod * 2.0f) - xFor (r, kMinPeriod);
            const bool everyOctave = r.getWidth() > 60.0f * 8.0f;

            g.setColour (osui::kBody.withAlpha (everyOctave ? 0.16f : 0.0f));
            if (everyOctave)
                for (float p = kMinPeriod; p <= kMaxPeriod; p *= 2.0f)
                    g.drawVerticalLine ((int) xFor (r, p), r.getY(), baseY);
            else
            {
                juce::ignoreUnused (spacing);
                for (float p = 0.01f; p <= kMaxPeriod; p *= 10.0f)
                {
                    g.setColour (osui::kBody.withAlpha (0.16f));
                    g.drawVerticalLine ((int) xFor (r, p), r.getY(), baseY);
                }
            }

            g.setColour (osui::kBody.withAlpha (0.32f));
            g.drawHorizontalLine ((int) baseY, r.getX(), r.getRight());

            // ---- the two taps -----------------------------------------------
            //  Filled up from the axis to the first repeat's height, because a
            //  tap is where the line leaves and the wall says how much of the
            //  window it has used.
            const juce::Colour main = accent_.base;
            const juce::Colour aux = accent_.tip;

            auto tap = [&] (float period, juce::Colour colour, float foot)
            {
                const float x = xFor (r, period);
                g.setColour (colour.withAlpha (0.10f * alpha));
                g.fillRect (juce::Rectangle<float> (x - 1.0f, r.getY(),
                                                    2.0f, baseY - r.getY()));
                g.setColour (colour.withAlpha (0.75f * alpha));
                g.drawLine (x, r.getY(), x, foot, 1.4f);
            };

            tap (shown_.period, main, baseY);
            if (shown_.usesAux())
                tap (shown_.periodAux, aux, baseY - 10.0f);

            // ---- the tail ----------------------------------------------------
            //  Repeat n arrives at n x period and has feedback^(n-1) of its
            //  level left. Stems rather than a smooth curve: a delay's repeats
            //  are discrete arrivals, and the gap between two of them *is* the
            //  sound.
            const float fb = juce::jlimit (0.0f, 0.995f, std::abs (shown_.feedback));

            juce::Path tail;
            bool started = false;
            int drawn = 0;

            for (int n = 1; n <= 96; ++n)
            {
                const float t = shown_.period * (float) n;
                if (t > kMaxPeriod)
                    break;

                const float h = std::pow (fb, (float) (n - 1));
                if (h < 0.02f)
                    break;

                const float x = xFor (r, t);
                const float y = baseY - tailH * h;

                if (! started)
                {
                    //  The tail starts where the first repeat lands. Before that
                    //  the wet signal is silence, and a line drawn in from the
                    //  left edge would say the input was already there at full
                    //  level - which is the dry signal's story, not this one's.
                    tail.startNewSubPath (x, y);
                    started = true;
                }
                else
                    tail.lineTo (x, y);

                //  Damping rounds the repeats off one by one, so it is drawn as
                //  the stems losing their tops: darker and shorter than the
                //  feedback alone would make them.
                const float damped = 1.0f - 0.45f * shown_.damping;
                g.setColour (main.withAlpha ((0.30f + 0.55f * h) * damped * alpha));
                g.drawLine (x, baseY, x, y, 1.0f);

                if (h > 0.06f)
                {
                    g.setColour (main.withAlpha (0.85f * damped * alpha));
                    g.fillEllipse (x - 1.8f, y - 1.8f, 3.6f, 3.6f);
                }

                ++drawn;
            }

            if (started)
            {
                g.setColour (main.withAlpha (0.80f * alpha));
                g.strokePath (tail, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved,
                                                                juce::PathStrokeType::rounded));
            }

            // ---- the aux line's own repeats ----------------------------------
            //  Fainter, and only the first four. Two interleaved series drawn
            //  equally loud is a thicker picture rather than a clearer one: what
            //  has to be legible is that there are two lines and where each
            //  one's first repeat lands, and the main tail already carries the
            //  decay.
            if (shown_.usesAux())
            {
                for (int n = 1; n <= 4; ++n)
                {
                    const float t = shown_.periodAux * (float) n;
                    if (t > kMaxPeriod)
                        break;

                    const float h = std::pow (fb, (float) (n - 1)) * 0.55f;
                    if (h < 0.04f)
                        break;

                    const float x = xFor (r, t);
                    g.setColour (aux.withAlpha ((0.20f + 0.55f * h) * alpha));
                    g.drawLine (x, baseY, x, baseY - tailH * h, 1.0f);
                }
            }

            // ---- what the numbers are ---------------------------------------
            //  On the band they are the chips in the head row, where the time
            //  can be clicked into a division; the card's copy has no row to put
            //  them on (89px), so it keeps the plain reading - the same split
            //  the distortion's head row makes.
            if (! header_.isEmpty())
            {
                drawHeader (g);
            }
            else if (r.getWidth() > 200.0f)
            {
                g.setFont (osui::labelFont (9.5f));
                g.setColour (osui::kOffText.withAlpha (0.85f * alpha));
                g.drawText (juce::String (timeText (shown_.period)) + "   "
                            + styleName (shown_.style),
                            r.reduced (4.0f, 2.0f), juce::Justification::topLeft, false);

                if (shown_.usesAux())
                {
                    g.setColour (aux.withAlpha (0.85f * alpha));
                    g.drawText ("aux " + juce::String (timeText (shown_.periodAux)),
                                r.reduced (4.0f, 2.0f), juce::Justification::topRight, false);
                }
            }

            if (! shown_.running)
                fxview::drawBypassed (g, r);

            for (int i = 0; i < (int) grabs().size(); ++i)
                fxview::drawHandle (g, grabs()[(size_t) i].at, accent_.base, hovered() == i);
        }

    private:
        //  Eighteen of the band's 131 pixels, the same row the distortion takes.
        //  It was 16 when the chips were drawn at 9px; the word is a title now
        //  (fxview::kChipFont) and a 14px chip was cropping it. The two pixels
        //  come out of the timeline, which has repeats to spare.
        static constexpr float kHeaderH = 18.0f;

        //  One chip: a rectangle, the control it opens, and the words on it. An
        //  empty `param` is a *reading*, not a control - the free time, the word
        //  "aux" - so it is drawn as plain text, has no box, and is skipped by
        //  hit-testing.
        struct Chip
        {
            juce::Rectangle<float> box;
            std::string param;
            juce::String text;
        };

        void layoutChips()
        {
            chips_.clear();
            hot_ = -1;

            //  Recorded even on the early return, so a band too narrow for a row
            //  does not ask for one on every tick.
            rowKey_ = shapeKey();

            if (header_.getWidth() < 240.0f)
                return;

            const juce::Font font = osui::labelFont (fxview::kChipFont);
            const auto widthOf = [&font] (const juce::String& t)
            {
                //  16, not 13: the word is drawn at the title size now and needs
                //  its own margin on both sides, and a chip whose text touches
                //  its plate reads as clipped rather than as tight.
                return juce::GlyphArrangement::getStringWidth (font, t) + 16.0f;
            };

            const auto row = header_.reduced (3.0f, 1.0f);

            const int sync     = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "sync")));
            const int auxSync  = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "aux_sync")));
            const int tempo    = juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "tempo"));
            const int auxTempo = juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "aux_tempo"));
            const int style    = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "style")));

            std::vector<Chip> left, right;

            left.push_back ({ {}, gatePrefix_ + "sync", syncWord (sync) });
            if (sync == 0)
                left.push_back ({ {}, {}, timeText (shown_.period) });
            else
                left.push_back ({ {}, gatePrefix_ + "tempo",
                                  divisionWord (gatePrefix_ + "tempo", tempo) });

            left.push_back ({ {}, gatePrefix_ + "style", styleName (style) });

            //  The second tap's pair, right-aligned where its readout used to
            //  be. Only when the style has a second tap at all.
            if (shown_.usesAux())
            {
                right.push_back ({ {}, {}, "AUX" });
                right.push_back ({ {}, gatePrefix_ + "aux_sync", syncWord (auxSync) });
                if (auxSync == 0)
                    right.push_back ({ {}, {}, timeText (shown_.periodAux) });
                else
                    right.push_back ({ {}, gatePrefix_ + "aux_tempo",
                                       divisionWord (gatePrefix_ + "aux_tempo", auxTempo) });
            }

            float x = row.getX();
            const auto lay = [&] (std::vector<Chip>& list)
            {
                for (auto& c : list)
                {
                    const float w = widthOf (c.text);
                    c.box = { x, row.getY(), w, row.getHeight() };
                    x += w + 5.0f;
                }
            };

            lay (left);

            if (! right.empty())
            {
                float total = 0.0f;
                for (auto& c : right)
                    total += widthOf (c.text) + 5.0f;

                x = row.getRight() - (total - 5.0f);
                lay (right);
            }

            chips_ = left;
            chips_.insert (chips_.end(), right.begin(), right.end());

            if (moddrag::traceEnabled())
            {
                juce::String line ("fxdelyhead row " + header_.toString());
                for (auto& c : chips_)
                    line += "  [" + juce::String (c.param) + " '" + c.text + "'] "
                            + c.box.toString();
                moddrag::trace (line);
            }
        }

        //  -1 when the point is not on a *control* (a reading does not count).
        int chipAt (juce::Point<float> p) const
        {
            for (int i = 0; i < (int) chips_.size(); ++i)
                if (! chips_[(size_t) i].param.empty()
                    && chips_[(size_t) i].box.expanded (1.0f, 2.0f).contains (p))
                    return i;

            return -1;
        }

        void openList (const std::string& name, juce::Rectangle<float> box)
        {
            const auto* d = detailsFor (name);
            if (d == nullptr || d->string_lookup == nullptr)
                return;

            const int lo = juce::roundToInt (d->min);
            const int hi = juce::roundToInt (d->max);
            const int cur = juce::jlimit (lo, hi, juce::roundToInt (engineRawValue (proc_, name)));

            juce::PopupMenu menu;
            for (int v = lo; v <= hi; ++v)
                menu.addItem (v - lo + 1, juce::String (d->string_lookup[v]), true, v == cur);

            //  Anchored to the chip's own corner, not to the component: a menu
            //  aligned to the whole view opens at the bottom of the picture.
            osui::menu::showAt (menu, *this,
                                localPointToGlobal (box.getBottomLeft().toInt()),
                                [safe = juce::Component::SafePointer<FxDelayView> (this),
                                 name, lo] (int result)
                                {
                                    if (safe == nullptr || result <= 0)
                                        return;
                                    safe->applyChoice (name, lo + result - 1);
                                });
        }

        //  The write path, separate from the menu so the rule below can be
        //  exercised without a pointer (see the self-check in resized()).
        void applyChoice (const std::string& name, int value)
        {
            proc_.setControlValue (name, (vital::mono_float) value);

            //  A division picked while the tap is free switches that tap to
            //  Tempo, so the choice is audible on the click that made it.
            if (juce::String (name).endsWith ("tempo"))
            {
                const std::string syncName = name.substr (0, name.size() - 5) + "sync";

                if (juce::roundToInt (engineRawValue (proc_, syncName)) == 0)
                    proc_.setControlValue (syncName, (vital::mono_float) 1);
            }

            syncFromEngine();

            //  ★ The row is laid out from the values it was built with, and the
            //  shape key in `syncFromEngine` is what notices a change - so a
            //  choice is covered by the same rule a patch load is, and there is
            //  only one place that decides when the row is rebuilt.
            repaint();
        }

        static juce::String syncWord (int sync)
        {
            switch (sync)
            {
                case 0:  return "FREE";
                case 1:  return "TEMPO";
                case 2:  return "DOTTED";
                case 3:  return "TRIPLET";
                default: return "FREE";
            }
        }

        //  The table is indexed by the parameter's *value*, not by its offset
        //  from min - `delay_tempo` runs 4..12 and its value 9 is "1/8".
        static juce::String divisionWord (const std::string& name, int value)
        {
            const auto* d = detailsFor (name);
            if (d == nullptr || d->string_lookup == nullptr)
                return {};

            const int lo = juce::roundToInt (d->min);
            const int hi = juce::roundToInt (d->max);
            return juce::String (d->string_lookup[juce::jlimit (lo, hi, value)]);
        }

        void drawHeader (juce::Graphics& g)
        {
            if (header_.getWidth() < 60.0f)
                return;

            g.setFont (osui::labelFont (fxview::kChipFont));

            for (int i = 0; i < (int) chips_.size(); ++i)
            {
                const auto& c = chips_[(size_t) i];
                const bool live = ! c.param.empty();
                const bool hot = live && i == hot_;

                //  A chip is a control of this pedal, so it wears this pedal's
                //  accent - the same argument as the distortion's head row
                //  (fxview::drawChipPlate). Its readings - the free time, the
                //  word AUX - stay plain text with no plate, because they cannot
                //  be pressed and must not look as if they can.
                fxview::drawChipPlate (g, c.box, accent_.base, live, hot);

                g.setColour (live ? osui::kBodyText
                                  : osui::kBodyText.withAlpha (0.55f));
                g.drawText (c.text, c.box.reduced (5.0f, 0.0f),
                            juce::Justification::centredLeft, false);
            }

            //  A hairline under the row: without it the chips float in the
            //  picture's space and read as annotations on the tail.
            g.setColour (osui::kBody.withAlpha (0.10f));
            g.drawHorizontalLine ((int) header_.getBottom(), header_.getX(), header_.getRight());
        }

        struct Settings
        {
            float period = 0.25f;      // seconds, the main line
            float periodAux = 0.25f;
            float feedback = 0.5f;
            float damping = 0.5f;
            int style = 0;
            bool running = true;

            //  Mono has one line. The other three read the aux frequency
            //  (delay.cpp:71-73), so on those the second upright is a real tap.
            bool usesAux() const { return style >= 1 && style <= 3; }

            bool sameAs (const Settings& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-3f; };
                return near (period, o.period) && near (periodAux, o.periodAux)
                    && near (feedback, o.feedback) && near (damping, o.damping)
                    && style == o.style && running == o.running;
            }
        };

        Settings read() const
        {
            Settings s;
            s.running = fxview::running (proc_, gatePrefix_);
            s.style = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "style")));
            s.feedback = juce::jlimit (-1.0f, 1.0f,
                                       engineRawValue (proc_, gatePrefix_ + "feedback"));
            s.damping = juce::jlimit (0.0f, 1.0f,
                                      engineRawValue (proc_, gatePrefix_ + "damping"));

            s.period = periodOf (gatePrefix_ + "frequency",
                                 engineRawValue (proc_, gatePrefix_ + "sync"),
                                 engineRawValue (proc_, gatePrefix_ + "tempo"));
            s.periodAux = periodOf (gatePrefix_ + "aux_frequency",
                                    engineRawValue (proc_, gatePrefix_ + "aux_sync"),
                                    engineRawValue (proc_, gatePrefix_ + "aux_tempo"));
            return s;
        }

        //  The period the engine will actually use. Two paths, exactly as
        //  TempoChooser has them (operators.cpp:318-344): free mode reads the
        //  frequency parameter, and the three synced modes make a frequency out
        //  of the tempo index and the host's clock. The parameter is log2(Hz),
        //  which is why the free path is a power and not a divide.
        float periodOf (const std::string& frequencyName, float syncRaw, float tempoRaw) const
        {
            const int sync = juce::jlimit (0, 3, juce::roundToInt (syncRaw));

            if (sync == 0)   // kFrequencyMode
            {
                const double hz = std::pow (2.0, (double) engineRawValue (proc_, frequencyName));
                return (float) (1.0 / juce::jmax (1.0e-6, hz));
            }

            const double bpm = proc_.hostClockAvailable() ? proc_.uiBpm() : proc_.internalBpm();
            const int index = juce::jlimit (0, vital::constants::kNumSyncedFrequencyRatios - 1,
                                            juce::roundToInt (tempoRaw + 0.3f));
            double ratio = (double) vital::constants::kSyncedFrequencyRatios[index];

            if (sync == 2)        // kDottedMode
                ratio *= 2.0 / 3.0;
            else if (sync == 3)   // kTripletMode
                ratio *= 3.0 / 2.0;

            const double frequency = ratio * (bpm / 60.0);
            return (float) (1.0 / juce::jmax (1.0e-6, frequency));
        }

        //  Whole milliseconds, always. A delay time is read to the millisecond
        //  and not to three of them, and `juce::String (float, int)` was
        //  measured here returning 153.893 where the call asked for no decimals -
        //  an int built from roundToInt cannot do that.
        static juce::String timeText (float seconds)
        {
            return juce::String (juce::roundToInt (seconds * 1000.0f)) + " ms";
        }

        //  The four styles, named the way the engine's enum does (delay.h:57-62).
        static juce::String styleName (int style)
        {
            switch (style)
            {
                case 0:  return "MONO";
                case 1:  return "STEREO";
                case 2:  return "PING PONG";
                case 3:  return "MID PING PONG";
                default: return {};
            }
        }

        std::string gatePrefix_;
        juce::Rectangle<float> header_;
        std::vector<Chip> chips_;
        int hot_ = -1;
        bool selftest_ = false;
        RowKey rowKey_;                 // the values `chips_` was built from
        Settings shown_;
    };

    // ---- the reverb, drawn as the thing it is -------------------------------
    //
    //  Two pictures side by side, and between them every parameter this pedal
    //  has that is a *shape*:
    //
    //    the room       `reverb_size` + `reverb_decay_time`   width and height
    //    the tone curve `reverb_pre_low_cutoff`, `reverb_pre_high_cutoff`,
    //                   `reverb_low_shelf_cutoff/gain`,
    //                   `reverb_high_shelf_cutoff/gain`
    //
    //  The room is the answer to "why does dragging only make it darker". It
    //  used to wrap the decay envelope around an axis, which put decay on the
    //  radius and left size with nothing to move but the ring spacing - so the
    //  only visible change during a size drag was the hover tint. Radius belongs
    //  to size: size is the one knob that means "how big is this space".
    //
    //  That is also the only fix there was for a complaint that could not be
    //  answered by renaming anything: SIZE says "bigger" and sounds *drier*.
    //  Both are true. reverb.cpp:163-175 sets size_mult = pow(2, size*4 - 3)
    //  (0.125x .. 2x), uses it to lengthen the loop delays, and then divides the
    //  per-loop gain by the same factor so that T60 does not change. Measured
    //  against the engine's own numbers: the spacing goes 19 -> 77 -> 306 ms
    //  while the tail stays exactly 1.00 s at every setting. 19 ms fuses into a
    //  continuous tail; 306 ms is a handful of separate repeats, which the ear
    //  reports as "less reverb". Drawn, turning size up opens the room out and
    //  the rings keep their ruler, so the knob stops lying.
    //
    //  The right half used to draw the tail as well - unity falling to -60 dB
    //  across a decade axis, with the network's echoes standing on it. It was
    //  the same two numbers a third time: its length was `reverb_decay_time` on
    //  a log axis where the room's height is that parameter on another, and its
    //  stem spacing was `reverb_size` where the room's width is. 390 px of the
    //  band restating the room, while six knobs - both shelves and the pre
    //  filter - had no picture at all (erra, 2026-11-19: "右侧这个曲线基本上
    //  就是和左侧圆柱一样的，感觉可以删掉了").
    //
    //  So the right half is the tone curve now. The reason it is worth the
    //  space is in reverb.cpp:283-298: a shelf here is not a volume, it is
    //  *damping* - it multiplies every trip round the network - so six dB of
    //  high shelf halves a one-second tail. A knob that halves the tail and
    //  shows nothing was the worst case on this page for "the picture answers
    //  what is happening".
    //
    //  Three honest limits, stated here rather than implied by the picture:
    //
    //    - The curve is the transfer of *one pass* through the loop, times the
    //      pre filter. The steady-state spectrum of the tail would be
    //      pre(f) / (1 - r(f)) and would climb towards a singularity as the tail
    //      lengthens, which is true of the sound and unreadable as a picture.
    //      Every reverb that draws this draws the per-pass version, and it is
    //      the one the knobs are: shape, not level.
    //    - Only one of the four containers is drawn. Its feedback delay is
    //      6753 samples (reverb.cpp:39-45) - the other three are 9701 / 3121 /
    //      4522 - but the tone section is the same four filters for all of them,
    //      so the shape does not depend on which one is picked.
    //    - The pre filter is pre-network and the shelves are in-loop, so they
    //      are not really one filter. Drawn as one curve because what a reader
    //      wants is "what the tail sounds like", and because splitting them into
    //      two curves in a 131px strip would be two half-readable shapes.
    //
    //  Chorus has no handle and no drawing any more. It used to show as a tick
    //  across the top of each echo stem; the stems are gone with the curve, and
    //  a fifth handle in a 586px plot would be a coin toss.
    class FxReverbView : public EngineView
    {
    public:
        FxReverbView (ErraSynthAudioProcessor& proc, Accent accent)
            : EngineView (proc, accent)
        {
            setCaptionVisible (false);
            setTooltip (kIdleTip);
            syncFromEngine();
        }

        void setEditable (bool on) override
        {
            pull_.setEditable (*this, on, kLiveTip, kIdleTip);
        }

        void resized() override
        {
            EngineView::resized();

            //  The handle geometry is published on the first paint, not here:
            //  resized() runs while the window is being laid out and isShowing()
            //  is still false, so the line this used to write never appeared in
            //  any trace. A layout change clears the flag so the next paint
            //  republishes it, which is the case a probe cares about (the band
            //  re-splits when the knob drawer opens).
            geoPublished_ = false;
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const Part p = hitTest (e.position);
            if (p == hover_)
                return;

            hover_ = p;

            //  The cursor says which axis the handle has before the hand
            //  commits: a shelf corner goes both ways, a pre corner only along
            //  the frequency axis.
            const bool bothWays = p == Part::body || p == Part::lowShelf || p == Part::highShelf;
            setMouseCursor (p == Part::none ? juce::MouseCursor::NormalCursor
                          : bothWays        ? juce::MouseCursor::UpDownLeftRightResizeCursor
                                            : juce::MouseCursor::LeftRightResizeCursor);
            repaint();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hover_ == Part::none)
                return;
            hover_ = Part::none;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            //  Right click is the modulation menu, as on every other cell and
            //  picture on this page: the grid beside this plot reaches the same
            //  three parameters, but the plot has to answer the gesture it has
            //  been given rather than do nothing.
            //
            //  Through the base class rather than through a temporary
            //  ModDropTarget: the view already is one, and a target built on the
            //  stack for the duration of the menu is a second copy of the name
            //  the menu outlives.
            if (e.mods.isPopupMenu())
            {
                const Part p = hitTest (e.position);
                if (p != Part::none)
                    openModulationMenuFor (paramFor (p));
                return;
            }

            drag_ = hitTest (e.position);
            if (moddrag::traceEnabled() && isShowing())
            {
                //  The zone geometry goes into the trace as well as the answer.
                //  Two presses at the same physical point reported different
                //  parts a minute apart, and without these four numbers there was
                //  no way to tell a hit-test bug from the band re-splitting
                //  underneath the probe (it was the band).
                const Zones zt = zonesOf (plot_);
                moddrag::trace ("fxreverb  down  part " + juce::String ((int) drag_)
                                + "  at " + e.getPosition().toString()
                                + "  barrel " + juce::String (zt.barrel.getX(), 1)
                                + ".." + juce::String (zt.barrel.getRight(), 1)
                                + "  tone " + juce::String (zt.tone.getX(), 1)
                                + ".." + juce::String (zt.tone.getRight(), 1)
                                + "  t60 " + juce::String (shown_.t60, 3)
                                + "  name " + partName (drag_));
            }
            pull_.begin (e);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            juce::Point<int> delta;
            if (drag_ == Part::none || ! pull_.travel (e, delta))
                return;

            //  Which axes a gesture has is the handle's own answer (axesFor), and
            //  so is the rectangle it is scaled against: the room is dragged
            //  across its own body, every tone handle across the tone zone -
            //  which is the axis the frequencies are actually drawn on, so the
            //  square under the hand keeps up with the hand.
            const Zones z = zonesOf (plot_);
            const bool onBody = drag_ == Part::body;

            if (fxdrag::apply (axesFor (drag_), delta, onBody ? z.barrel : z.tone, proc_))
                syncFromEngine();
        }

        void mouseUp (const juce::MouseEvent&) override { drag_ = Part::none; }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const Part p = hitTest (e.position);
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxreverb  dbl  part " + juce::String ((int) p)
                                + "  name " + partName (p)
                                + "  at " + e.getPosition().toString()
                                + "  clicks " + juce::String (e.getNumberOfClicks()));
            if (p == Part::none)
                return;

            //  A shelf goes back to flat in one gesture: corner and depth both.
            //  The room's double click puts size back, which is the number its
            //  width is drawn from; the pedal's own knobs are the way to reset
            //  decay.
            resetPart (p);
        }

        void syncFromEngine() override
        {
            const Settings s = read();

            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxreverb  size " + juce::String (s.size, 3)
                                + "  t60 " + juce::String (s.t60, 3)
                                + "  pre " + juce::String (s.preDelay, 4)
                                + "  spacing " + juce::String (s.spacing, 4)
                                + "  chorus " + juce::String (s.chorus, 3)
                                + "  running " + juce::String (s.running ? 1 : 0)
                                //  The tone section, so a probe can compare the
                                //  curve it photographed with the numbers it was
                                //  drawn from rather than with the knob positions.
                                + "  tone " + juce::String (s.preLow, 1)
                                + " " + juce::String (s.preHigh, 1)
                                + " " + juce::String (s.lowCut, 1)
                                + " " + juce::String (s.lowGain, 2)
                                + " " + juce::String (s.highCut, 1)
                                + " " + juce::String (s.highGain, 2));

            if (s.sameAs (shown_))
                return;
            shown_ = s;
            repaint();
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 8.0f || r.getHeight() < 8.0f)
                return;

            //  Two zones when there is room for them: the room, which carries the
            //  two shape parameters; and the tone curve, which carries the four
            //  that had no picture. On a card (83 px) the room takes the whole
            //  strip - see zonesOf().
            //
            //  There used to be a third: a column of three numbers down the right
            //  edge. It is gone. At 123 px wide and 131 tall the three labels and
            //  their values overlapped each other into one unreadable block, and
            //  every one of those numbers is already printed on the knob that
            //  owns it.
            const Zones z = zonesOf (r);

            if (z.barrel.getWidth() > 40.0f)
                drawBarrel (g, z.barrel, shown_.running);

            //  A card leaves the tone zone empty; an empty rectangle would make
            //  drawTone plot a zero-width axis, so it is not called at all.
            if (z.tone.getWidth() > 40.0f)
                drawTone (g, z.tone, shown_.running);

            if (! shown_.running)
                fxview::drawBypassed (g, r);
        }

        //  ---- the tone curve -------------------------------------------------
        //  What it is a picture of, and why it replaced the decay curve, is in
        //  the comment above responseDbAt(). Three things are drawn: the decade
        //  grid the whole page shares, the unity line the shape is read against,
        //  and the response itself.
        void drawTone (juce::Graphics& g, juce::Rectangle<float> r, bool lit)
        {
            if (r.getWidth() < 40.0f || r.getHeight() < 24.0f)
                return;

            const fxview::DbWindow window = toneWindow();

            //  The named decades stop eleven pixels short of the floor: that
            //  strip is where the words go, and a grid line through a word is a
            //  word nobody reads. Same treatment as the EQ's.
            //
            //  Everything this picture has to place - the words' shelf, the pre
            //  lane along it, the four handles - comes out of toneGeo(), because
            //  hitTest has to land on exactly what paint drew and a second copy
            //  of this arithmetic is how a handle ends up drawn in one place and
            //  grabbable in another.
            const ToneGeo geo = toneGeo (r);
            const float axisY = geo.axisY;

            //  Once per layout *or per change of the numbers it carries*,
            //  and from the paint rather than from resized(): this is where the
            //  geometry is settled and where isShowing() is finally true. A
            //  probe aims at the squares a hand would aim at instead of solving
            //  the axis arithmetic a second time and being wrong about the
            //  plot's 3 px inset and the tone zone's 6 px one.
            //
            //  Republished when the six values move, because the handles are
            //  placed *from* those values: a probe that set a corner and then
            //  clicked where the trace last said the handle was would be aiming
            //  at where it used to be. Six comparisons, so a view whose
            //  parameters are still costs nothing.
            const bool stale = ! geoPublished_
                            || geoPreLow_  != shown_.preLow  || geoPreHigh_ != shown_.preHigh
                            || geoLowCut_  != shown_.lowCut  || geoLowGain_ != shown_.lowGain
                            || geoHighCut_ != shown_.highCut || geoHighGain_ != shown_.highGain;

            if (moddrag::traceEnabled() && stale)
            {
                geoPublished_ = true;
                geoPreLow_  = shown_.preLow;  geoPreHigh_ = shown_.preHigh;
                geoLowCut_  = shown_.lowCut;  geoLowGain_ = shown_.lowGain;
                geoHighCut_ = shown_.highCut; geoHighGain_ = shown_.highGain;

                moddrag::trace ("fxreverb  rect  screen " + getScreenBounds().toString()
                                + "  local " + getLocalBounds().toString()
                                + (geo.valid
                                     ? "  lo " + juce::String (geo.preLo.x, 1) + "," + juce::String (geo.preLo.y, 1)
                                     + "  hi " + juce::String (geo.preHi.x, 1) + "," + juce::String (geo.preHi.y, 1)
                                     + "  low " + juce::String (geo.lowDot.x, 1) + "," + juce::String (geo.lowDot.y, 1)
                                     + "  high " + juce::String (geo.highDot.x, 1) + "," + juce::String (geo.highDot.y, 1)
                                     : juce::String ("  no tone zone")));
            }

            g.setColour (osui::kBody.withAlpha (lit ? 0.18f : 0.11f));
            for (double hz = 100.0; hz < fxview::kFMax; hz *= 10.0)
                g.drawVerticalLine ((int) fxview::xForHz (r, hz), r.getY(), axisY);

            g.setColour (osui::kBody.withAlpha (lit ? 0.35f : 0.20f));
            g.drawHorizontalLine ((int) fxview::yForDb (r, 0.0, window), r.getX(), r.getRight());

            //  The curve. Sampled once per pixel of width: the pre filter's skirts
            //  are one-pole, so they are already smooth at that pitch, and a
            //  spline through the samples would round off the corners the two
            //  shelves make - the corners are the part being read.
            juce::Path p;
            const int steps = juce::jlimit (32, 320, (int) r.getWidth());
            for (int i = 0; i <= steps; ++i)
            {
                const float x = r.getX() + r.getWidth() * (float) i / (float) steps;
                const float hz = (float) fxview::hzForX (r, x);
                const float y = fxview::yForDb (r, responseDbAt (hz), window);

                if (i == 0) p.startNewSubPath (x, y);
                else        p.lineTo (x, y);
            }

            //  Filled down to the axis line, not to the floor: the strip under
            //  it belongs to the words.
            juce::Path filled (p);
            filled.lineTo (r.getRight(), axisY);
            filled.lineTo (r.getX(), axisY);
            filled.closeSubPath();

            //  A tint, not a slab. At a tenth of the accent the fill ran from the
            //  curve straight down to the axis and, sitting right against the
            //  room's edge, its left wall read as a card boundary - two pictures
            //  side by side instead of one band. Half of that is enough to give
            //  the line a body.
            g.setColour (accent_.base.withAlpha (lit ? 0.05f : 0.03f));
            g.fillPath (filled);

            //  ---- what the network is fed ---------------------------------------
            //  The pre filter is a band-pass - LP(pre_low) minus LP(pre_high),
            //  unity between the two corners and falling either side
            //  (reverb.cpp:123-127). The composite curve contains it, but a curve
            //  cannot say *where the band is* at a glance: the eye has to find
            //  two corners and infer an extent from them. So the band is drawn as
            //  an object of its own: a wash on a lane along the floor, bounded by
            //  a hairline and closed at each end by a square handle.
            //
            //  A lane of its own rather than a ribbon at unity, and this is the
            //  part worth explaining. Both pre corners default to the bass end
            //  (8.2 Hz, the parameter's note 0), where the window has already run
            //  out - a handle drawn *on* the curve there would sit at the floor,
            //  reading as "the input is cut to nothing" when what is true is
            //  that the corner is below the picture. The lane says the same
            //  thing at every setting: this is the door, these are its sides,
            //  and everything between them gets in.
            //
            //  After the fill, not before. The first attempt drew this under the
            //  curve's own 5% wash and then measured it as invisible at 1x (10
            //  states shot at 13:47): 14% of the accent under a 5% screen of the
            //  same colour is not a band, it is a slightly different shade of
            //  background. The band goes on top of the fill and under the line.
            if (geo.valid && std::abs (geo.preHi.x - geo.preLo.x) > 1.0f)
            {
                const bool hot = isPre (hover_);

                //  Between the two corners whichever way round they are: the
                //  knobs allow pre_low above pre_high - the engine then subtracts
                //  the *wider* low-pass from the narrower one, which inverts the
                //  band rather than emptying it - and a picture that blinked out
                //  at that point would be a picture pretending the state is
                //  impossible.
                const float x0 = juce::jmin (geo.preLo.x, geo.preHi.x);
                const float x1 = juce::jmax (geo.preLo.x, geo.preHi.x);
                const float top = geo.laneY - 4.0f;
                const juce::Rectangle<float> band (x0, top, x1 - x0, 8.0f);

                g.setColour (accent_.base.withAlpha (hot ? 0.16f : (lit ? 0.10f : 0.06f)));
                g.fillRoundedRectangle (band, 2.5f);

                //  One hairline along the top so the band has an edge to see:
                //  a wash alone, over a wash, has no boundary, and at 131 px the
                //  boundary is the whole reading. Not on the floor, because the
                //  axis line is already there.
                g.setColour (accent_.base.withAlpha (hot ? 0.34f : (lit ? 0.20f : 0.11f)));
                g.drawLine (x0 + 2.0f, top, x1 - 2.0f, top, 1.0f);
            }

            g.setColour (accent_.base.withAlpha (lit ? 0.85f : 0.40f));
            g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));

            //  The words: faint and small, because they are scale and not data.
            //  No plate behind them - the fill under the curve is a tenth of the
            //  accent, which is light enough to read through, and the two grey
            //  blocks the old decay curve put over its axis are exactly what erra
            //  asked to be rid of (2026-11-19: "这一整块不要").
            g.setColour (osui::kOffText.withAlpha (lit ? 0.75f : 0.45f));
            g.setFont (osui::labelFont (8.0f));
            static const char* const words[] = { "100", "1k", "10k" };
            for (int i = 0; i < 3; ++i)
            {
                const double hz = i == 0 ? 100.0 : (i == 1 ? 1000.0 : 10000.0);
                g.drawText (words[i],
                            juce::Rectangle<float> (fxview::xForHz (r, hz) - 15.0f,
                                                    axisY + 1.0f, 30.0f, 10.0f),
                            juce::Justification::centred, false);
            }

            if (! geo.valid)
                return;

            //  ---- the four handles ----------------------------------------------
            //  Two shapes, because they are two different kinds of number and a
            //  hand should be able to tell them apart before hovering:
            //
            //    squares on the floor  -> the pre filter's two corners. Across
            //                             only: a corner of a band has no depth.
            //    dots on the curve     -> the shelves. Across is the corner, up
            //                             and down is how much that end is damped.
            //
            //  A dot sits at its shelf's *gain*, not on the response line. The
            //  response at a shelf's own corner is only half the gain, and the
            //  pre filter has already moved the curve there besides, so a dot
            //  pinned to the line would not track a vertical drag one to one -
            //  it would slide at half speed and leave the hand behind. At the
            //  gain it is a level the reader already knows how to read, and the
            //  drag is exact.
            drawPreHandle (g, geo.preLo, accent_.base, hover_ == Part::preLow, lit);
            drawPreHandle (g, geo.preHi, accent_.base, hover_ == Part::preHigh, lit);

            //  Drawn after the curve so a dot is never buried by the line it
            //  belongs to. Same call the EQ band makes, so the two pictures in
            //  this page put the same white puck under the same ring.
            fxview::drawHandle (g, geo.lowDot, accent_.base, hover_ == Part::lowShelf);
            fxview::drawHandle (g, geo.highDot, accent_.base, hover_ == Part::highShelf);
        }

        //  A square version of fxview::drawHandle, for the pre corners. Same
        //  white fill and accent ring - it is the same family of object - but a
        //  square edge, because the distinction this picture has to make is
        //  "these two come in a pair and only go sideways".
        static void drawPreHandle (juce::Graphics& g, juce::Point<float> at,
                                   juce::Colour accent, bool hot, bool lit)
        {
            const float h = hot ? 3.6f : 3.0f;

            g.setColour (accent.withAlpha (hot ? 0.22f : 0.10f));
            g.fillRoundedRectangle (at.x - h - 2.5f, at.y - h - 2.5f,
                                    (h + 2.5f) * 2.0f, (h + 2.5f) * 2.0f, 3.0f);

            g.setColour (juce::Colours::white.withAlpha (hot ? 0.95f : (lit ? 0.78f : 0.55f)));
            g.fillRoundedRectangle (at.x - h, at.y - h, h * 2.0f, h * 2.0f, 1.0f);

            g.setColour (accent.withAlpha (hot ? 1.0f : (lit ? 0.80f : 0.55f)));
            g.drawRoundedRectangle (at.x - h, at.y - h, h * 2.0f, h * 2.0f, 1.0f,
                                    hot ? 1.6f : 1.2f);
        }

        // ---- the room ------------------------------------------------------
        //  A chamber in wireframe, one knob per dimension:
        //
        //      SIZE   -> radius    a bigger room is wider
        //      DECAY  -> height    a longer tail is taller
        //
        //  The previous drawing wrapped the decay envelope around an axis, so the
        //  radius *was* the decay and `reverb_size` only moved the ring spacing a
        //  couple of pixels. Dragging size changed nothing a hand could see - the
        //  only thing that moved was the hover tint, which is what "it goes
        //  darker instead of wider" was about. Radius belongs to size, because
        //  size is the one knob that means "how big is this room".
        //
        //  Straight walls, not a taper. Until the 10:0x build the floor was 0.88
        //  of the mouth and the rings shrank with it, which turned the room into
        //  a spinning top: a cone with a point down at the floor. The taper was
        //  only ever there to suggest perspective, and at a hundred pixels wide
        //  it suggested a spinning top instead. A room's walls are parallel, and
        //  so are a cylinder's, so the rings now keep the mouth's width the
        //  whole way down and what changes as they fall is the level alone -
        //  which is what the fade was always meant to say.
        //
        //  The rings are a ruler for the body's height, and they dim towards the
        //  floor because that is the level falling away - see the block above
        //  the loop for why they are no longer one per echo. Not animated: 30 Hz
        //  for as long as the pedal is on screen is a lot of power for a
        //  rotation.
        void drawBarrel (juce::Graphics& g, juce::Rectangle<float> r, bool lit)
        {
            if (r.getWidth() < 24.0f || r.getHeight() < 24.0f)
                return;

            const bool hot = hover_ == Part::body;
            const float cx = r.getCentreX();

            //  size -> radius. 0.20..0.42 of the zone's width, so the widest room
            //  still leaves its rim clear of both edges of the zone.
            const float R = r.getWidth() * (0.20f + 0.22f * juce::jlimit (0.0f, 1.0f, shown_.size));
            const float ry = R * 0.17f;     // how open the mouth looks

            //  decay -> height across the parameter's own twelve octaves
            //  (15.6 ms .. 64 s): the shortest room is a squat disc, the longest
            //  fills the zone. Never zero, because this object is also the handle
            //  for both parameters and a shape with no height has nowhere to
            //  grab.
            const float t60 = juce::jlimit (0.015625f, 64.0f, juce::jmax (1.0e-4f, shown_.t60));
            const float u = (float) (std::log2 ((double) t60 / 0.015625) / 12.0);
            const float hMax = juce::jmax (8.0f, r.getHeight() - 2.0f * ry);
            const float h = hMax * (0.34f + 0.66f * juce::jlimit (0.0f, 1.0f, u));

            //  Centred in the band, not hung from the top. `topY` used to be
            //  `r.getY() + ry`, so a short room sat against the ceiling and left
            //  a void under it - at 0.25 s the gap was 7 px above and 69 px below
            //  (10:26 build, measured), which reads as a drawing that fell off the
            //  top rather than as a small room. The mouth now takes half of the
            //  slack, so the same room sits in the middle of the card.
            const float topY = r.getY() + ry + (hMax - h) * 0.5f;
            const float botY = topY + h;

            // ---- the air inside ---------------------------------------------
            //  A plain column, filled. The two rounds - the mouth and the floor -
            //  are drawn on top of it as separate paths rather than bent into the
            //  fill: an earlier version put them into the same path and JUCE's
            //  addArc starts a new subpath instead of joining, which drew a
            //  diagonal across the shape (seen on the 23:12 build).
            juce::Path volume;
            volume.startNewSubPath (cx - R, topY);
            volume.lineTo (cx - R, botY);
            volume.lineTo (cx + R, botY);
            volume.lineTo (cx + R, topY);
            volume.closeSubPath();

            g.setGradientFill (juce::ColourGradient (accent_.base.withAlpha (lit ? 0.13f : 0.07f),
                                                     cx, topY,
                                                     accent_.base.withAlpha (0.0f),
                                                     cx, botY, false));
            g.fillPath (volume);

            // ---- the rings ----------------------------------------------------
            //  One axis per parameter, and the rings belong to the decay.
            //
            //  Until the 12:10 build the count was the echo count
            //  (`t60 / spacing`), which made the rings a second, contradictory
            //  reading of size: a small room has 19 ms echoes and so drew a
            //  dense cylinder, a big one has 306 ms echoes and drew three rings.
            //  Width said "bigger", ink said "more"; erra read the ink and
            //  reported size as inverted (2026-11-19). It is not - the engine
            //  scales the loop 0.125x..2x with size (reverb.cpp:162-163) and the
            //  knob prints that percent straight - but a picture that argues
            //  with itself is a picture that is wrong.
            //
            //  So the rings are now a *drawing ruler*: one every 7 px of body,
            //  3..16 of them. The body's height already is the tail, so a longer
            //  tail gets more rings and a shorter one gets fewer, and size is
            //  answered by exactly one thing on screen - how wide the room is.
            //  7 px is the pitch at which two 1 px strokes still read as two
            //  (measured on the 10:08 build, where 4.7 px fused into a coil).
            const int rings = juce::jlimit (3, 16, (int) (h / 7.0f));

            for (int i = 1; i < rings; ++i)
            {
                const float p = (float) i / (float) rings;
                const float y = topY + h * p;

                g.setColour (accent_.base.withAlpha ((lit ? 0.22f : 0.12f) * (1.0f - 0.78f * p)));
                g.drawEllipse (cx - R, y - ry, R * 2.0f, ry * 2.0f, 1.0f);
            }

            // ---- the walls ----------------------------------------------------
            //  Plumb, both of them: a room drawn in this projection has parallel
            //  sides, and a rim that leans is the one line that made the old
            //  shape read as a cone rather than as a space.
            g.setColour (accent_.base.withAlpha (hot ? 0.95f : (lit ? 0.60f : 0.34f)));
            g.drawLine (cx - R, topY, cx - R, botY, hot ? 1.6f : 1.1f);
            g.drawLine (cx + R, topY, cx + R, botY, hot ? 1.6f : 1.1f);

            // ---- the floor ----------------------------------------------------
            //  The near half of the bottom ellipse, and only that: the far half is
            //  inside the body. Drawn before the mouth so the mouth's cavity fill
            //  cannot cover it.
            {
                //  Angles here run from 12 o'clock clockwise, not from 3 o'clock
                //  like the maths convention: `pi/2 .. 3pi/2` is the *near* half
                //  of the ellipse, and `0 .. pi` - the obvious guess - draws the
                //  right-hand half and turns the room into a bowl with no
                //  bottom. That is what the 00:36 build shipped.
                juce::Path floorArc;
                floorArc.addCentredArc (cx, botY, R, ry, 0.0f,
                                        juce::MathConstants<float>::halfPi,
                                        juce::MathConstants<float>::halfPi * 3.0f, true);
                g.setColour (accent_.base.withAlpha (lit ? 0.30f : 0.16f));
                g.strokePath (floorArc, juce::PathStrokeType (1.0f));
            }

            // ---- the mouth -----------------------------------------------------
            //  Cavity first, then the near rim hard and the far rim soft: the two
            //  halves at the same weight is what made the first version read as a
            //  line drawn across the top of a shape rather than as an opening.
            const juce::Rectangle<float> mouth (cx - R, topY - ry, R * 2.0f, ry * 2.0f);
            g.setColour (accent_.base.withAlpha (lit ? 0.055f : 0.03f));
            g.fillEllipse (mouth);

            {
                juce::Path backArc;
                backArc.addCentredArc (cx, topY, R, ry, 0.0f,
                                       juce::MathConstants<float>::halfPi * 3.0f,
                                       juce::MathConstants<float>::halfPi * 5.0f, true);
                g.setColour (accent_.base.withAlpha (lit ? 0.34f : 0.18f));
                g.strokePath (backArc, juce::PathStrokeType (1.0f));

                juce::Path frontArc;
                frontArc.addCentredArc (cx, topY, R, ry, 0.0f,
                                        juce::MathConstants<float>::halfPi,
                                        juce::MathConstants<float>::halfPi * 3.0f, true);
                g.setColour (accent_.base.withAlpha (hot ? 0.95f : (lit ? 0.62f : 0.32f)));
                g.strokePath (frontArc, juce::PathStrokeType (hot ? 1.5f : 1.1f));
            }
        }

    private:
        //  What this picture can move: the room - an area, both of its axes at
        //  once - and the four tone corners. The tone handles are points and are
        //  tested *before* the room, for the reason every bug this picture has
        //  had was one of: a thin handle that loses to a rectangle around it is
        //  unreachable. (The old curve lost its zero-pre-delay upright to the
        //  barrel and its shortest tail to that upright, 2026-11-18.)
        enum class Part { none, body, preLow, preHigh, lowShelf, highShelf };

        //  The two corners of the input band, as opposed to the two shelves.
        static bool isPre (Part p)
        {
            return p == Part::preLow || p == Part::preHigh;
        }

        //  The trace's own spelling of a part. The enum's numbers move whenever
        //  a part is added, and a log line that says "highShelf" survives that.
        static const char* partName (Part p)
        {
            switch (p)
            {
                case Part::body:      return "body";
                case Part::preLow:    return "preLow";
                case Part::preHigh:   return "preHigh";
                case Part::lowShelf:  return "lowShelf";
                case Part::highShelf: return "highShelf";
                default:              return "none";
            }
        }

        static std::string paramFor (Part p)
        {
            switch (p)
            {
                case Part::preLow:    return "reverb_pre_low_cutoff";
                case Part::preHigh:   return "reverb_pre_high_cutoff";
                case Part::lowShelf:  return "reverb_low_shelf_cutoff";
                case Part::highShelf: return "reverb_high_shelf_cutoff";
                default: break;
            }

            //  The room carries two parameters and one right click can only name
            //  one of them. Size is the one its width is drawn from, and the menu
            //  it opens lists the whole pedal anyway.
            return "reverb_size";
        }

        //  The two axes under each handle. An empty name is an axis the handle
        //  does not have: a pre corner is a place on a frequency axis and has no
        //  vertical degree of freedom at all, while a shelf corner has both -
        //  where it turns and how far down the other side sits.
        //
        //  The pairs are the knob's own two parameters, so a drag writes the
        //  same numbers the knob writes and the picture cannot drift from the
        //  panel.
        static fxdrag::Axes axesFor (Part p)
        {
            switch (p)
            {
                case Part::body:      return { "reverb_size", "reverb_decay_time" };
                case Part::lowShelf:  return { "reverb_low_shelf_cutoff", "reverb_low_shelf_gain" };
                case Part::highShelf: return { "reverb_high_shelf_cutoff", "reverb_high_shelf_gain" };
                default:              return { paramFor (p), "" };
            }
        }

        //  Double click. A shelf is a corner *and* a depth, and putting one back
        //  means both - restoring only the corner would leave the curve bent.
        //  The pre corners are one number each, against a floor the reader
        //  cannot see, so they name only themselves.
        void resetPart (Part p)
        {
            bool moved = false;

            if (p == Part::lowShelf)  moved = nudgeToDefault ("reverb_low_shelf_gain");
            if (p == Part::highShelf) moved = nudgeToDefault ("reverb_high_shelf_gain");
            if (nudgeToDefault (paramFor (p))) moved = true;

            if (moved)
                syncFromEngine();
        }

        bool nudgeToDefault (const std::string& name)
        {
            const auto* d = detailsFor (name);
            if (d == nullptr || ! pull_.on())
                return false;

            const float back = d->default_value - engineRawValue (proc_, name);
            return std::abs (back) > 1.0e-5f && fxview::nudge (proc_, name, back);
        }

        //  Where the two zones are. Split here rather than in paint() because
        //  hitTest has to land in exactly the same rectangles the paint used,
        //  and a second copy of this arithmetic is how a handle ends up drawn in
        //  one place and grabbable in another.
        //
        //  Proportions rather than fixed widths, off the measurements taken on
        //  the installed build (2026-11-18): the detail band gives the picture
        //  558 px, of which the room takes a third. Capped against its own
        //  height so the picture still reads when the knob drawer is shut and
        //  the plot is 880 wide: a room wider than 1.35 x its height stops being
        //  a room and becomes a wall.
        struct Zones
        {
            juce::Rectangle<float> barrel, tone;
        };

        Zones zonesOf (juce::Rectangle<float> r) const
        {
            Zones z;

            //  Below this two zones would each be a smudge: the card. It shows
            //  the room and nothing else (erra, 2026-11-19: "上方的那个小窗块
            //  能不能显示圆柱"). The tone curve is the wrong thumbnail there for
            //  the same reason the decay curve was: at 230 px the shelf corners
            //  and the decade words fuse into a smudge, and the one thing the
            //  window still says clearly is the shape of the room. The tone curve
            //  keeps the detail band, where there is room for its axis.
            if (r.getWidth() < 340.0f)
            {
                z.barrel = r;
                return z;
            }

            const float bodyW = juce::jmin (r.getWidth() * 0.34f, r.getHeight() * 1.35f);

            z.barrel = r.removeFromLeft (bodyW).reduced (2.0f, 0.0f);
            z.tone = r.reduced (6.0f, 0.0f);
            return z;
        }

        //  ---- the tone curve, which replaced the decay curve ------------------
        //
        //  Until 2026-11-19 the right half of this picture drew the tail: unity
        //  falling to -60 dB across a fixed four-decade time axis.
        //
        //  It is gone, and not because it was wrong: it was the same two numbers
        //  the room already carries. The barrel's height is `decay_time` on a
        //  log2 scale and the curve's length was `decay_time` on a log10 one; the
        //  barrel's width is `size` and the stems' spacing was `size` again.
        //  Everything a reader got from the curve that the barrel does not say -
        //  the pre-delay upright, the decade words, the echo stems - was three
        //  facts for 390 px of duplication (erra, 2026-11-19: "右侧这个曲线基本
        //  上就是和左侧圆柱一样的，感觉可以删掉了").
        //
        //  What goes there instead is the one section of this pedal that had no
        //  picture at all: the four tone knobs. They were invisible, and the
        //  reason that matters is in reverb.cpp - a shelf here is not a level,
        //  it is *damping*. It multiplies each trip round the network
        //  (:283-298), so six dB of high shelf halves a one-second tail. A knob
        //  that halves the tail and shows nothing is the worst case for "the
        //  picture answers what is happening".
        //
        //  Same frequency axis as the EQ pedal and the delay's pass band
        //  (fxview::kFMin .. kFMax), so a cutoff means one x on this page.
        //
        //  The window is this picture's own, +6 .. -36 dB, and not
        //  fxview::DbWindow::filterMagnitude(). Two reasons, both about reading
        //  the shelf: at 24/-48 a six-decibel step is eight pixels on a 131px
        //  band, which is a step you can see but not aim at; and the pre filter
        //  needs the depth, because it is a band-pass whose skirts fall at six
        //  dB per octave to the floor. 42 dB over 131 px gives 14 px to the
        //  shelf and still holds the skirt.
        static fxview::DbWindow toneWindow() { return { 6.0, -36.0 }; }

        //  The response, in dB, at one frequency: the same arithmetic the drawing
        //  uses, in a form the four handles will be placed from. The chain, in
        //  the order the engine applies it (reverb.cpp:242-249 and :283-298):
        //
        //    pre     filtered = LP(pre_low) - LP(pre_high)   a band-pass, unity
        //                                                    across, falling either
        //                                                    side of the two corners
        //    high    h = lp + a * (w - lp)                   a = the shelf's gain
        //    low     w -= lp * (1 - a)
        //
        //  A one-pole, as the engine actually builds it. vital's OnePoleFilter
        //  (filters/one_pole_filter.h) is not the textbook `y += c (x - y)`: it
        //  updates its state twice per sample (:41-47) and takes
        //
        //      c = tan (theta / (theta + 1)),   theta = pi fc / sr
        //
        //  which is the bilinear prewarp (:52-56), so the corner is at fc and the
        //  response dies at Nyquist rather than levelling off. Written out here
        //  as c (1 + z^-1) / (1 - A z^-1), A = 1 - 2c, because the arithmetic is
        //  four lines and this view must not start depending on the filter
        //  headers for a picture.
        //
        //  The reason it is this and not the analog 1/(1 + jf/fc): the two agree
        //  to a tenth of a dB through the middle and part company near the top -
        //  measured against this picture's own pixels on 2026-11-19, the analog
        //  form was up to 5 dB high at 16 kHz, which is a fifth of the picture's
        //  whole vertical window. The rate is the 44.1 kHz reference the rest of
        //  this file already measures loops at (kBaseLoopSecs), so the shape does
        //  not change when the interface is opened in a 48 kHz session.
        //
        //  Everything else is complex arithmetic: the pre filter subtracts two of
        //  these, and each shelf mixes one with the dry signal by its gain. The
        //  0.25 the engine scales the pre filter by (:245) is left out - it is a
        //  constant on the whole curve, and a picture starting at -12 dB for
        //  arithmetic reasons would be read as tone.
        static constexpr float kRefRate = 44100.0f;

        float responseDbAt (float hz) const
        {
            auto lp = [] (float f, float fc)
            {
                constexpr float kPi = 3.14159265358979323846f;
                const float theta = kPi * juce::jmax (0.5f, fc) / kRefRate;
                const float c = std::tan (theta / (theta + 1.0f));
                const float a = 1.0f - 2.0f * c;
                const float w = 2.0f * kPi * f / kRefRate;

                const float re = 1.0f - a * std::cos (w);
                const float im = a * std::sin (w);
                const float d = re * re + im * im;

                const float nr = c * (1.0f + std::cos (w));
                const float ni = -c * std::sin (w);

                return std::pair<float, float> ((nr * re + ni * im) / d,
                                                (ni * re - nr * im) / d);
            };

            auto mul = [] (std::pair<float, float> a, std::pair<float, float> b)
            {
                return std::pair<float, float> (a.first * b.first - a.second * b.second,
                                                a.first * b.second + a.second * b.first);
            };

            const auto pl = lp (hz, fxview::hzForNoteValue (shown_.preLow));
            const auto ph = lp (hz, fxview::hzForNoteValue (shown_.preHigh));
            std::pair<float, float> h (pl.first - ph.first, pl.second - ph.second);

            const float al = juce::Decibels::decibelsToGain (shown_.lowGain, -60.0f);
            const float ah = juce::Decibels::decibelsToGain (shown_.highGain, -60.0f);

            const auto ll = lp (hz, fxview::hzForNoteValue (shown_.lowCut));
            const auto hl = lp (hz, fxview::hzForNoteValue (shown_.highCut));

            h = mul (h, std::pair<float, float> (1.0f - (1.0f - al) * ll.first,
                                                 -(1.0f - al) * ll.second));
            h = mul (h, std::pair<float, float> (ah + (1.0f - ah) * hl.first,
                                                 (1.0f - ah) * hl.second));

            const float mag = juce::jmax (1.0e-5f, std::sqrt (h.first * h.first + h.second * h.second));
            return 20.0f * std::log10 (mag);
        }

        struct Settings
        {
            float size = 0.5f;
            float t60 = 1.0f;
            float preDelay = 0.0f;
            float spacing = 0.05f;
            float chorus = 0.0f;

            //  The four knobs that had no picture of their own. Cutoffs are the
            //  MIDI notes the engine reads (synth_parameters.cpp:142-152: 0..128,
            //  i.e. 8.2 Hz .. 13.3 kHz); the two gains are dB and the engine only
            //  ever takes them *down* from unity (reverb.cpp:141-145 clamps
            //  -24..0, the parameter itself stops at -6).
            float preLow = 0.0f, preHigh = 110.0f;
            float lowCut = 0.0f, lowGain = 0.0f;
            float highCut = 90.0f, highGain = -1.0f;

            bool running = true;

            bool sameAs (const Settings& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-3f; };
                return near (size, o.size) && near (t60, o.t60)
                    && near (preDelay, o.preDelay) && near (spacing, o.spacing)
                    && near (chorus, o.chorus)
                    && near (preLow, o.preLow) && near (preHigh, o.preHigh)
                    && near (lowCut, o.lowCut) && near (lowGain, o.lowGain)
                    && near (highCut, o.highCut) && near (highGain, o.highGain)
                    && running == o.running;
            }
        };

        //  reverb.cpp:39-45, container 0 channel 0: the loop the picture's row
        //  of stems is drawn from. At 44.1 kHz it is 153.1 ms, and size scales
        //  it by 0.125x .. 2x.
        static constexpr float kBaseLoopSecs = 6753.2f / 44100.0f;

        static float spacingForSize (float size)
        {
            return std::pow (2.0f, juce::jlimit (0.0f, 1.0f, size) * 4.0f - 3.0f) * kBaseLoopSecs;
        }

        //  `reverb_decay_time` is an exponential parameter on -6..6
        //  (synth_parameters.cpp:158): the engine reads pow(2, value) seconds,
        //  which is 1/64 s .. 64 s with 1 s at the default 0.
        static float secsForDecay (float value)
        {
            return std::pow (2.0f, juce::jlimit (-6.0f, 6.0f, value));
        }

        //  Where the tone picture's landmarks are, in one place.
        //
        //  paint() and hitTest() both come through here, so the squares a hand
        //  aims at are the squares the drawing put down. The two things that are
        //  not obvious:
        //
        //  - the lane. The pre corners sit on a strip along the floor, 4.5 px
        //    above the axis line and clear of the words under it. That is the
        //    whole point of the shape (see the band in drawTone): both corners
        //    default below the window's floor, so a handle on the curve would be
        //    pinned to the bottom pixel and tell nobody anything.
        //  - the clamp on x. A cutoff of 8.2 Hz is left of kFMin, and its handle
        //    would otherwise be drawn half outside the zone, where a press
        //    misses it. Four pixels in, at every edge.
        struct ToneGeo
        {
            bool valid = false;
            juce::Rectangle<float> r;
            float axisY = 0.0f;
            float laneY = 0.0f;
            juce::Point<float> preLo, preHi, lowDot, highDot;
        };

        ToneGeo toneGeo (juce::Rectangle<float> r) const
        {
            ToneGeo g;

            if (r.getWidth() < 40.0f || r.getHeight() < 24.0f)
                return g;

            g.valid = true;
            g.r = r;
            g.axisY = r.getBottom() - 11.0f;
            g.laneY = g.axisY - 4.5f;

            const float x0 = r.getX() + 8.0f;
            const float x1 = r.getRight() - 8.0f;

            auto xOf = [&] (float note)
            {
                return juce::jlimit (x0, x1,
                                     fxview::xForHz (r, fxview::hzForNoteValue (note)));
            };

            g.preLo = { xOf (shown_.preLow),  g.laneY };
            g.preHi = { xOf (shown_.preHigh), g.laneY };

            //  The shelves' dots sit at their gain, between the unity line and
            //  the -6 dB the parameter stops at; clamped so a dot can never be
            //  drawn on top of the decade words.
            const auto window = toneWindow();
            const float top = r.getY() + 5.0f;
            const float floor = g.axisY - 6.0f;

            g.lowDot  = { xOf (shown_.lowCut),
                          juce::jlimit (top, floor, fxview::yForDb (r, shown_.lowGain, window)) };
            g.highDot = { xOf (shown_.highCut),
                          juce::jlimit (top, floor, fxview::yForDb (r, shown_.highGain, window)) };
            return g;
        }

        //  The room owns its whole rectangle: it is the one part of the picture
        //  with no handle inside it, so there is nothing for a pointer there to
        //  mean other than "this object".
        //
        //  The four tone handles are tested first, and the order inside them is
        //  also deliberate: the pre squares are the smallest targets on the
        //  picture (7 px) and they live in a lane nothing else occupies, then the
        //  shelf dots at 10 px. Every bug this picture's hit test has ever had
        //  was a thin handle losing to a rectangle around it, so the thin ones go
        //  first and the rectangle is asked last.
        Part hitTest (juce::Point<float> at) const
        {
            if (! plot_.contains (at))
                return Part::none;

            const Zones z = zonesOf (plot_);
            const ToneGeo geo = toneGeo (z.tone);

            if (geo.valid)
            {
                if (std::abs (at.x - geo.preLo.x) <= 7.0f
                    && std::abs (at.y - geo.laneY) <= 7.0f)
                    return Part::preLow;

                if (std::abs (at.x - geo.preHi.x) <= 7.0f
                    && std::abs (at.y - geo.laneY) <= 7.0f)
                    return Part::preHigh;

                if (at.getDistanceFrom (geo.lowDot) <= 10.0f)
                    return Part::lowShelf;

                if (at.getDistanceFrom (geo.highDot) <= 10.0f)
                    return Part::highShelf;
            }

            if (z.barrel.contains (at))
                return Part::body;

            return Part::none;
        }

        Settings read() const
        {
            Settings s;
            s.running = fxview::running (proc_, "reverb_");
            s.size = juce::jlimit (0.0f, 1.0f,
                                   fxview::liveValue (proc_, "reverb_", "reverb_size"));
            s.t60 = secsForDecay (fxview::liveValue (proc_, "reverb_", "reverb_decay_time"));
            s.preDelay = juce::jlimit (0.0f, 0.3f,
                                       fxview::liveValue (proc_, "reverb_", "reverb_delay"));
            s.chorus = juce::jlimit (0.0f, 1.0f,
                                     fxview::liveValue (proc_, "reverb_", "reverb_chorus_amount"));
            s.spacing = spacingForSize (s.size);

            //  The tone section, in the engine's own units: no conversion here,
            //  because the axis is a frequency axis and hzForNoteValue is what
            //  turns a note into an x. Read through liveValue like everything
            //  else, so a modulator on a shelf moves the curve rather than only
            //  the knob.
            s.preLow  = fxview::liveValue (proc_, "reverb_", "reverb_pre_low_cutoff");
            s.preHigh = fxview::liveValue (proc_, "reverb_", "reverb_pre_high_cutoff");
            s.lowCut  = fxview::liveValue (proc_, "reverb_", "reverb_low_shelf_cutoff");
            s.lowGain = fxview::liveValue (proc_, "reverb_", "reverb_low_shelf_gain");
            s.highCut = fxview::liveValue (proc_, "reverb_", "reverb_high_shelf_cutoff");
            s.highGain = fxview::liveValue (proc_, "reverb_", "reverb_high_shelf_gain");
            return s;
        }

        static constexpr const char* kIdleTip =
            "The room, from size and decay; the tone curve beside it, from the "
            "pre filter and the two shelves";
        static constexpr const char* kLiveTip =
            "Drag the room for size (across) and decay (up and down); the squares "
            "along the floor are the input band's two corners, the dots on the "
            "curve are each shelf's corner (across) and depth (up and down); "
            "double-click a handle to put it back, right-click to modulate";

        Settings shown_;
        fxdrag::Pull pull_;
        Part drag_ = Part::none;
        Part hover_ = Part::none;

        //  Whether this layout's handle positions have been written to the
        //  trace, and the six values they were written for. Cleared by resized()
        //  and rewritten by the next paint.
        bool geoPublished_ = false;
        float geoPreLow_ = -1.0f, geoPreHigh_ = -1.0f;
        float geoLowCut_ = -1.0f, geoLowGain_ = 1.0f;
        float geoHighCut_ = -1.0f, geoHighGain_ = 1.0f;
    };

    // ---- a compressor's three transfer curves -------------------------------
    //
    //  Vital's CompressorEditor draws the same picture once per band
    //  (editor_components/compressor_editor.cpp): the input level swept across,
    //  the level the band's compressor answers with up it. Its arithmetic is
    //  three lines (:705-712) over vital::utils::interpolate, which is
    //  from + t * (to - from) (framework/utils.h:133-135):
    //
    //      in < lower  ->  in + lower_ratio * (lower - in)
    //      in > upper  ->  in + upper_ratio * (upper - in)
    //      otherwise   ->  in
    //
    //  Taken rather than approximated: this curve is a knee and two straight
    //  pieces, so an interpolate that is off by a little puts the knee in the
    //  wrong place and the picture stops being evidence. The same reasoning the
    //  shaper below is written under.
    //
    //  Two departures from vital's layout, both because the rectangle here is
    //  84x125 where vital's editor is a wide panel:
    //
    //    - The bands are stacked rather than side by side. Across, three ways of
    //      78px is 26px of input axis each, and a 26px axis cannot show where a
    //      knee is; down, every band gets the whole 78px.
    //    - The band `gain` is not drawn. It is live - the engine applies it
    //      after the compressor, as dbToMagnitude on that band's output
    //      (effects/compressor.cpp:123-138, :291-294) - but that makes it a
    //      level rather than part of the shape, and vital's own editor leaves it
    //      out of this picture too (compressor_editor.cpp:520-533 reads only the
    //      thresholds and the ratios).
    //
    //  The mode switch decides which bands are live, with vital's own reading of
    //  it (editor_sections/compressor_section.cpp:137-143): a band is engaged
    //  when the mode names it or names the multiband, and the middle band is
    //  always there - in single-band mode it *is* the whole compressor
    //  (effects/compressor.cpp:330-333). An idle band is drawn dim rather than
    //  dropped, so the panel count never changes under the eye.
    class FxCompressorView : public EngineView
    {
    public:
        FxCompressorView (ErraSynthAudioProcessor& proc, Accent accent,
                          const std::string& gatePrefix)
            : EngineView (proc, accent), gatePrefix_ (gatePrefix)
        {
            setCaptionVisible (false);
            setIdleTip ("Each band's compression curve, from its own thresholds and ratios");

            for (const char* p : { "compressor_low_", "compressor_band_", "compressor_high_" })
            {
                Band b;
                b.prefix = p;
                bands_.push_back (b);
            }

            syncFromEngine();
        }

        void syncFromEngine() override
        {
            const Settings s = read();

            // Every number the three curves are drawn from, published before the
            // early return so a test can read them on every tick.
            if (moddrag::traceEnabled() && isShowing())
                for (size_t i = 0; i < s.bands.size(); ++i)
                    moddrag::trace ("fxcomp  band " + juce::String ((int) i)
                                    + "  lower " + juce::String (s.bands[i].lower, 2)
                                    + "  lower_ratio " + juce::String (s.bands[i].lowerRatio, 3)
                                    + "  upper " + juce::String (s.bands[i].upper, 2)
                                    + "  upper_ratio " + juce::String (s.bands[i].upperRatio, 3)
                                    + "  on " + juce::String (s.bands[i].on ? 1 : 0)
                                    + "  running " + juce::String (s.running ? 1 : 0));

            //  The audio-rate side: how loud each band is right now. Vital
            //  publishes exactly these six numbers as status outputs
            //  (synthesis/effects_engine/sound_engine.cpp:92-97) and they are
            //  means *squared*, so a level in dB is 10 log10 of the raw value -
            //  not 20, which would be the amplitude.
            //
            //  Smoothed here rather than read raw: the editor ticks at 30Hz and
            //  a meter that snaps to every sample-poll reads as noise. The two
            //  coefficients are an attack and a release rather than one
            //  low-pass, so a transient still arrives in ~50ms while a fall is
            //  unhurried - which is what every hardware meter does and why
            //  theirs are readable.
            bool moved = false;
            for (size_t i = 0; i < bands_.size(); ++i)
            {
                const float tin  = levelDb (bands_[i].prefix + "input", s.running);
                const float tout = levelDb (bands_[i].prefix + "output", s.running);

                const float ain  = lvlInited_ ? settle (lvl_[i][0], tin)  : tin;
                const float aout = lvlInited_ ? settle (lvl_[i][1], tout) : tout;

                if (std::abs (ain - lvl_[i][0]) > 0.02f || std::abs (aout - lvl_[i][1]) > 0.02f)
                    moved = true;

                lvl_[i][0] = ain;
                lvl_[i][1] = aout;
            }
            lvlInited_ = true;

            // Only when it moved: this runs at 30Hz and a line per tick would
            // bury every other reading in the trace. A probe that wants to see
            // the meter follow a note only needs the last one it wrote.
            if (moved && moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxcomp  lvl  in "
                                + juce::String (lvl_[0][0], 1) + " "
                                + juce::String (lvl_[1][0], 1) + " "
                                + juce::String (lvl_[2][0], 1) + "  out "
                                + juce::String (lvl_[0][1], 1) + " "
                                + juce::String (lvl_[1][1], 1) + " "
                                + juce::String (lvl_[2][1], 1));

            if (s.sameAs (shown_) && ! moved)
                return;
            shown_ = s;
            repaint();
        }

        // ---- the band's copy is editable, the card's is not ----------------
        //
        //  It used to be a read-only picture on both, on the argument that a
        //  grab radius in 78px is a coin toss. That argument was about the
        //  width, and the width was the thing this pedal bought: the band now
        //  draws three columns of 142 and the twelve threshold/ratio parameters
        //  have no dial left, so the picture is not a second way to do what the
        //  grid does - it is the only way.
        void setEditable (bool on) override
        {
            pull_.setEditable (*this, on,
                               "Drag a threshold line for its level, above or below it for"
                               " its ratio; Shift moves all three bands; right-click to modulate",
                               "Three bands of compression on one -80..0 dB axis");
        }

        void resized() override
        {
            EngineView::resized();

            //  Where this picture actually is, on every layout. The band
            //  publishes its own rectangle once per layout too, but those
            //  numbers are the band's - a reader has to know how this view sits
            //  inside it, and gets it wrong the moment the window moves between
            //  the dump and the click. A test should aim at what the component
            //  itself says, not at what arithmetic says.
            if (moddrag::traceEnabled())
                moddrag::trace ("fxcomp  rect  screen " + getScreenBounds().toString()
                                + "  local " + getLocalBounds().toString());
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const Hit h = hitTest (e.position);
            if (h.band == hover_.band && h.handle == hover_.handle)
                return;

            hover_ = h;
            setMouseCursor (h.valid() ? juce::MouseCursor::UpDownResizeCursor
                                      : juce::MouseCursor::NormalCursor);
            repaint();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (! hover_.valid())
                return;
            hover_ = {};
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            //  Right click is the modulation menu. The twelve parameters have no
            //  cell any more, so without this the only way to put an LFO on a
            //  threshold would be the matrix page's list - and the menu already
            //  has "Connect to", which is the half a drop provided.
            if (e.mods.isPopupMenu())
            {
                const Hit h = hitTest (e.position);
                if (h.valid())
                    openModulationMenuFor (bands_[(size_t) h.band].prefix + suffixOf (h.handle));
                return;
            }

            drag_ = hitTest (e.position);
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxcomp  down  band " + juce::String (drag_.band)
                                + "  handle " + juce::String (suffixOf (drag_.handle))
                                + "  at " + e.getPosition().toString());
            pull_.begin (e);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            juce::Point<int> delta;
            if (! drag_.valid() || ! pull_.travel (e, delta))
                return;

            dragBy ((float) delta.y, e.mods.isShiftDown());
        }

        void mouseUp (const juce::MouseEvent&) override { drag_ = {}; }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const Hit h = hitTest (e.position);
            if (! h.valid())
                return;

            const std::string name = bands_[(size_t) h.band].prefix + suffixOf (h.handle);
            if (const auto* d = detailsFor (name))
                fxview::nudge (proc_, name,
                               (float) d->default_value - engineRawValue (proc_, name));
            syncFromEngine();
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 8.0f || r.getHeight() < 24.0f)
                return;

            //  A picture this narrow is the card's mini map (84px), where three
            //  columns of 28px would be unreadable, so it keeps the stacked
            //  curves. The band's copy is 426 and draws what vital draws.
            if (r.getWidth() < 150.0f)
            {
                drawStacked (g, r);
                return;
            }

            drawColumns (g, r);
        }

        // ---- the narrow copy: three stacked transfer curves -----------------
        void drawStacked (juce::Graphics& g, juce::Rectangle<float> r) const
        {
            static constexpr float kGap = 3.0f;
            const float panelH = (r.getHeight() - kGap * 2.0f) / 3.0f;
            if (panelH < 8.0f)
                return;

            for (int i = 0; i < (int) shown_.bands.size(); ++i)
            {
                const juce::Rectangle<float> panel (r.getX(),
                                                    r.getY() + (float) i * (panelH + kGap),
                                                    r.getWidth(), panelH);
                drawBand (g, panel, shown_.bands[(size_t) i], bandName (i), shown_.running,
                          lvl_[i][0]);
            }

            if (! shown_.running)
            {
                fxview::drawBypassed (g, r);
            }
        }

    private:
        // One band of the compressor. `prefix` is a whole parameter prefix and
        // not a suffix: the three bands are three unrelated names, so there is
        // nothing for a suffix to hang off.
        struct Band
        {
            std::string prefix;
            float lower = -80.0f, upper = 0.0f;
            float lowerRatio = 0.0f, upperRatio = 1.0f;
            bool on = true;

            bool sameAs (const Band& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-3f; };
                return near (lower, o.lower) && near (upper, o.upper)
                    && near (lowerRatio, o.lowerRatio) && near (upperRatio, o.upperRatio)
                    && on == o.on;
            }
        };

        struct Settings
        {
            std::vector<Band> bands;
            bool running = true;

            bool sameAs (const Settings& o) const
            {
                if (running != o.running || bands.size() != o.bands.size())
                    return false;
                for (size_t i = 0; i < bands.size(); ++i)
                    if (! bands[i].sameAs (o.bands[i]))
                        return false;
                return true;
            }
        };

        Settings read() const
        {
            Settings s;
            s.running = fxview::running (proc_, gatePrefix_);

            // The mode is a picker, not a sweep, so it is read raw and rounded.
            // vital's own values (effects/compressor.h:102-108): multiband 0,
            // low 1, high 2, single 3.
            const int mode = juce::roundToInt (engineRawValue (proc_, "compressor_enabled_bands"));
            const bool lowOn  = (mode == 0 || mode == 1);
            const bool highOn = (mode == 0 || mode == 2);

            for (size_t i = 0; i < bands_.size(); ++i)
            {
                const Band& src = bands_[i];
                Band b;
                b.prefix = src.prefix;
                b.on = (i == 1) || (i == 0 ? lowOn : highOn);
                b.lower      = juce::jlimit (-80.0f, 0.0f,
                                             fxview::liveValue (proc_, gatePrefix_,
                                                                src.prefix + "lower_threshold"));
                b.upper      = juce::jlimit (-80.0f, 0.0f,
                                             fxview::liveValue (proc_, gatePrefix_,
                                                                src.prefix + "upper_threshold"));
                b.lowerRatio = juce::jlimit (-1.0f, 1.0f,
                                             fxview::liveValue (proc_, gatePrefix_,
                                                                src.prefix + "lower_ratio"));
                b.upperRatio = juce::jlimit (0.0f, 1.0f,
                                             fxview::liveValue (proc_, gatePrefix_,
                                                                src.prefix + "upper_ratio"));
                s.bands.push_back (b);
            }
            return s;
        }

        // One of the six levels, in dB. -80 rather than -inf when the band is
        // not running or the engine has not published yet: the axis starts
        // there, so that is the value that means "nothing on this line".
        float levelDb (const std::string& name, bool running) const
        {
            if (! running)
                return (float) kMinDb;

            const float ms = fxview::statusValue (proc_, name);
            if (ms <= 1.0e-9f)
                return (float) kMinDb;

            return juce::jlimit ((float) kMinDb, (float) kMaxDb,
                                 10.0f * std::log10 (ms));
        }

        // Attack fast, release slow, both as one step of an exponential. At
        // 30Hz, 0.55 is a 50ms attack and 0.18 a 150ms release.
        static float settle (float current, float target)
        {
            const float k = target > current ? 0.55f : 0.18f;
            return current + (target - current) * k;
        }

        // vital's CompressorEditor::getCompressedDb (compressor_editor.cpp:705-712),
        // with utils::interpolate written out.
        static double compressedDb (double in, const Band& b)
        {
            if (in < (double) b.lower)
                return in + (double) b.lowerRatio * ((double) b.lower - in);
            if (in > (double) b.upper)
                return in + (double) b.upperRatio * ((double) b.upper - in);
            return in;
        }

        // The window both axes share: the engine's own -80..0 dB, which is
        // vital's CompressorEditor::kMinDb/kMaxDb (compressor_editor.h:32-33) and
        // the range every threshold here is held in too (SerumTables.h:1333-1346).
        static constexpr double kMinDb = -80.0, kMaxDb = 0.0;

        static float xForDb (juce::Rectangle<float> r, double db)
        {
            return r.getX() + r.getWidth() * (float) ((db - kMinDb) / (kMaxDb - kMinDb));
        }

        // Clamped, so an expander asked for more than 80dB of reduction piles up
        // on the floor of its panel instead of leaving the rectangle.
        static float yForDb (juce::Rectangle<float> r, double db)
        {
            const double t = (kMaxDb - juce::jlimit (kMinDb, kMaxDb, db)) / (kMaxDb - kMinDb);
            return r.getY() + r.getHeight() * (float) t;
        }

        static juce::String bandName (int i)
        {
            return i == 0 ? "LOW" : (i == 1 ? "MID" : "HIGH");
        }

        void drawBand (juce::Graphics& g, juce::Rectangle<float> r, const Band& b,
                       const juce::String& name, bool running, float inDb) const
        {
            const bool live = b.on && running;
            const juce::Colour ink = live ? accent_.base : osui::kOffText.withAlpha (0.70f);

            // Where the input passes straight through. Drawn first and under the
            // curve, so an idle band still shows what it is declining to do.
            g.setColour (osui::kBody.withAlpha (0.20f));
            g.drawLine (xForDb (r, kMinDb), yForDb (r, kMinDb),
                        xForDb (r, kMaxDb), yForDb (r, kMaxDb), 1.0f);

            juce::Path p;
            const int steps = juce::jmax (24, (int) r.getWidth() * 2);
            for (int k = 0; k <= steps; ++k)
            {
                const double in = kMinDb + (kMaxDb - kMinDb) * (double) k / (double) steps;
                const float x = xForDb (r, in);
                const float y = yForDb (r, compressedDb (in, b));
                if (k == 0)
                    p.startNewSubPath (x, y);
                else
                    p.lineTo (x, y);
            }
            g.setColour (ink);
            g.strokePath (p, juce::PathStrokeType (live ? 1.8f : 1.2f,
                                                  juce::PathStrokeType::curved,
                                                  juce::PathStrokeType::rounded));

            // The two knees, where the curve stops following the input. Both sit
            // on the straight-through line, because a threshold is a level the
            // compressor leaves alone - that is what makes it a threshold.
            g.setColour (live ? accent_.tip : osui::kOffText.withAlpha (0.70f));
            for (double thr : { (double) b.lower, (double) b.upper })
                g.fillEllipse (xForDb (r, thr) - 1.6f, yForDb (r, thr) - 1.6f, 3.2f, 3.2f);

            //  Where the signal is, right now. A dot on the transfer curve is
            //  what that curve is for and a bar is not: x is the level coming
            //  in, and y is read off the curve - because on a transfer curve
            //  the output *is* a function of the input, and putting the dot at
            //  the engine's measured output instead would draw two numbers that
            //  are not the same quantity in a multiband setup (the module
            //  reports the band's level from a different point than its
            //  threshold is compared at).
            //
            //  The curve itself was checked against the engine rather than
            //  assumed: with one band, one threshold and a held note, the
            //  measured slope over ratio 0.2..1.0 came back 0.22 / 0.40 / 0.61
            //  / 0.82 / 1.04 - i.e. `ratio`, and not the `ratio / 2` that
            //  compressor.cpp:84's * 0.5f suggests, because the threshold it is
            //  compared with is squared in the same line.
            //
            //  Below -79 there is nothing to point at - a silent band would
            //  park a dot on the axis floor and read as "the meter is stuck".
            if (live && inDb > (float) kMinDb + 0.8f)
            {
                const float x = xForDb (r, (double) inDb);
                const float y = yForDb (r, compressedDb ((double) inDb, b));

                g.setColour (accent_.base.withAlpha (0.32f));
                g.drawVerticalLine ((int) std::round (x), r.getY() + 1.0f, r.getBottom() - 1.0f);

                g.setColour (accent_.base.withAlpha (0.38f));
                g.drawEllipse (x - 4.4f, y - 4.4f, 8.8f, 8.8f, 1.0f);

                g.setColour (accent_.tip);
                g.fillEllipse (x - 2.4f, y - 2.4f, 4.8f, 4.8f);
            }

            // The band's name, top left, the way the shaper names its type - three
            // identical panels have to say which is which.
            g.setColour ((live ? accent_.tip : osui::kOffText).withAlpha (0.90f));
            g.setFont (osui::uifont::font (osui::metrics::kFontTiny, true));
            g.drawText (name, r.reduced (3.0f, 0.0f), juce::Justification::topLeft, false);
        }

        // ---- the wide picture: vital's three columns ------------------------
        //
        //  interface/editor_components/compressor_editor.cpp, reduced to what a
        //  125px band can hold: three equal columns on one -80..0 dB axis, each
        //  band's two thresholds as horizontal lines, its two ratios as the fan
        //  of fading lines above and below them, and the band's live input and
        //  output as a hairline and a slab.
        //
        //  It is also the control, which is the whole reason the twelve
        //  threshold/ratio dials left the grid. kGrabRadius 8 on a 125px axis is
        //  five decibels of slack, and the two lines are twenty apart in the
        //  default patch. Same table as vital's: the nearer line wins, the space
        //  above the upper line is the upper ratio, the space below the lower
        //  line is the lower one, and the space between the lines does nothing
        //  because nothing happens there.
        static constexpr float kAxisW  = 26.0f;
        static constexpr float kNameH  = 13.0f;
        static constexpr float kColGap = 6.0f;
        static constexpr float kGrab   = 8.0f;   // vital's kGrabRadius

        void columnRects (juce::Rectangle<float> r, juce::Rectangle<float>* out) const
        {
            const float left = r.getX() + kAxisW;
            const float w = (r.getRight() - left - kColGap * 2.0f) / 3.0f;
            const float top = r.getY() + kNameH;
            const float h = juce::jmax (8.0f, r.getBottom() - top - 1.0f);
            for (int i = 0; i < 3; ++i)
                out[i] = { left + (float) i * (w + kColGap), top, w, h };
        }

        void drawColumns (juce::Graphics& g, juce::Rectangle<float> r) const
        {
            juce::Rectangle<float> cols[3];
            columnRects (r, cols);

            // The scale, once, at the left: three columns of the same dB have no
            // business each labelling its own axis.
            g.setFont (osui::labelFont (9.0f));
            for (int db = 0; db >= -80; db -= 20)
            {
                const float y = yForDb (cols[0], (double) db);
                g.setColour (osui::kBody.withAlpha (db == 0 ? 0.26f : 0.14f));
                g.drawHorizontalLine ((int) std::round (y), r.getX() + kAxisW - 3.0f, r.getRight());
                g.setColour (osui::kOffText.withAlpha (0.85f));
                g.drawText (juce::String (db), (int) r.getX(), (int) (y - 6.0f),
                            22, 12, juce::Justification::centredRight, false);
            }

            for (int i = 0; i < 3; ++i)
                drawColumn (g, cols[i], i, r.getY());

            if (! shown_.running)
                fxview::drawBypassed (g, r);
        }

        void drawColumn (juce::Graphics& g, juce::Rectangle<float> c, int i, float nameTop) const
        {
            const auto& b = shown_.bands[(size_t) i];
            const bool live = b.on && shown_.running;

            g.setColour (osui::kPageBg.withAlpha (b.on ? 0.60f : 0.28f));
            g.fillRoundedRectangle (c, 3.0f);

            g.setColour ((live ? accent_.tip : osui::kOffText).withAlpha (0.90f));
            g.setFont (osui::labelFont (9.0f));
            g.drawText (bandName (i), c.getX() + 2.0f, nameTop,
                        c.getWidth() - 4.0f, kNameH, juce::Justification::centredLeft, false);

            if (! b.on)
            {
                //  A band that is switched out has to *say* so, not just stop
                //  drawing. Measured on this build (2026-11-17, modes 0..3):
                //  the plate a silent band keeps differs from a live one by
                //  1.02:1 - (229,234,242) against (227,232,241) - so the only
                //  cue was the ink dropping from 17.8% of the column to 4.9%.
                //  An empty column reads as "nothing to show"; this word is the
                //  difference between that and "switched off", and it is the
                //  one place `enabled_bands` is written down on the picture.
                g.setColour (osui::kOffText.withAlpha (0.80f));
                g.setFont (osui::uifont::font (osui::metrics::kFontTiny, true));
                g.drawText ("OFF", c.reduced (0.0f, kNameH), juce::Justification::centred, false);
                return;
            }

            // Ratios first, under the lines: a fan is the slope a threshold's
            // ratio buys, so the line has to read on top of it.
            drawFan (g, c, b, true);
            drawFan (g, c, b, false);

            drawThreshold (g, c, b.upper, hover_.band == i && hover_.handle == Handle::upper, true);
            drawThreshold (g, c, b.lower, hover_.band == i && hover_.handle == Handle::lower, false);

            // The meter, vital's own two marks (compressor_editor.cpp:487-505):
            // a hairline at the input and a slab at the output, both a fifth of
            // the column wide and centred. The gap between them is the gain
            // reduction, which is the one thing this picture says that a
            // transfer curve cannot say directly.
            if (live && lvl_[i][0] > (float) kMinDb + 0.8f)
            {
                const float w = juce::jmax (10.0f, c.getWidth() * 0.18f);
                const float x = c.getCentreX() - w * 0.5f;

                g.setColour (accent_.base.withAlpha (0.60f));
                g.fillRect (x, yForDb (c, (double) lvl_[i][0]) - 1.0f, w, 2.0f);

                g.setColour (accent_.tip);
                g.fillRect (x, yForDb (c, (double) lvl_[i][1]) - 2.5f, w, 5.0f);
            }
        }

        // The fan: for each ten-decibel step of input away from the threshold,
        // the level it comes out at. Heavy ratios pile the lines up against the
        // threshold, which is what "10:1" looks like; 1:1 spreads them evenly,
        // which is what no compression looks like.
        void drawFan (juce::Graphics& g, juce::Rectangle<float> c, const Band& b, bool upper) const
        {
            const float thr = upper ? b.upper : b.lower;
            int first = upper ? (int) std::ceil (thr / 10.0f) * 10
                              : (int) std::floor (thr / 10.0f) * 10;
            if (first == juce::roundToInt (thr))
                first += upper ? 10 : -10;

            for (int k = 0; k < 8; ++k)
            {
                const int inDb = first + (upper ? k : -k) * 10;
                if (inDb > 0 || inDb < (int) kMinDb)
                    break;

                const float y = yForDb (c, compressedDb ((double) inDb, b));
                g.setColour (accent_.base.withAlpha (0.05f + 0.20f * (1.0f - (float) k / 8.0f)));
                g.fillRect (c.getX() + 6.0f, y - 1.0f, c.getWidth() - 12.0f, 2.0f);
            }
        }

        void drawThreshold (juce::Graphics& g, juce::Rectangle<float> c, float db,
                            bool hot, bool above) const
        {
            const float y = yForDb (c, (double) db);
            const float h = hot ? 5.0f : 2.0f;

            //  Darker than the fan on purpose: the fan is the slope the line
            //  buys, and it has to read as the line's shadow rather than as
            //  another line. accent_.tip is the darker half of the pedal's pair.
            g.setColour (accent_.tip.withAlpha (hot ? 1.0f : 0.86f));
            g.fillRect (c.getX() + 2.0f, y - h * 0.5f, c.getWidth() - 4.0f, h);

            //  The number the dial used to carry, on the far side of the line
            //  from its partner so the pair can never collide. Without it the
            //  only way to read a threshold would be to hover it, and a picture
            //  whose four numbers are invisible is a picture you cannot set up.
            g.setColour (osui::kBodyText.withAlpha (0.80f));
            g.setFont (osui::labelFont (8.5f));
            g.drawText (juce::String (db, 1), (int) c.getX() + 2, (int) (above ? y - 12.0f : y + 3.0f),
                        (int) c.getWidth() - 5, 11, juce::Justification::centredRight, false);
        }

        // ---- what the picture edits -----------------------------------------
        enum class Handle { none, upper, lower, upperRatio, lowerRatio };

        struct Hit
        {
            int band = -1;
            Handle handle = Handle::none;
            bool valid() const { return band >= 0 && handle != Handle::none; }
        };

        static const char* suffixOf (Handle h)
        {
            switch (h)
            {
                case Handle::upper:      return "upper_threshold";
                case Handle::lower:      return "lower_threshold";
                case Handle::upperRatio: return "upper_ratio";
                case Handle::lowerRatio: return "lower_ratio";
                default:                 return "";
            }
        }

        Hit hitTest (juce::Point<float> p) const
        {
            if (shown_.bands.size() < 3)
                return {};

            juce::Rectangle<float> cols[3];
            columnRects (plot_, cols);

            for (int i = 0; i < 3; ++i)
            {
                if (! cols[i].expanded (0.0f, 4.0f).contains (p))
                    continue;

                const auto& b = shown_.bands[(size_t) i];
                if (! b.on)
                    return {};

                const float yU = yForDb (cols[i], (double) b.upper);
                const float yL = yForDb (cols[i], (double) b.lower);
                const float dU = std::abs (p.y - yU);
                const float dL = std::abs (p.y - yL);

                if (dU <= kGrab && dU < dL) return { i, Handle::upper };
                if (dL <= kGrab)            return { i, Handle::lower };
                if (p.y < yU - kGrab)       return { i, Handle::upperRatio };
                if (p.y > yL + kGrab)       return { i, Handle::lowerRatio };
                return {};
            }
            return {};
        }

        //  `dy` is the pointer's travel downwards, which is how a mouse reports
        //  it - not "up is positive". Every sum below turns that into the
        //  parameter's own direction: down lowers a threshold, and down deepens
        //  a ratio (which is vital's choice of sign, kRatioEditMultiplier).
        void dragBy (float dy, bool shift)
        {
            juce::Rectangle<float> cols[3];
            columnRects (plot_, cols);
            const float h = juce::jmax (8.0f, cols[0].getHeight());

            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxcomp  drag  dy " + juce::String (dy, 2)
                                + "  h " + juce::String (h, 1));

            const int first = shift ? 0 : drag_.band;
            const int last  = shift ? 2 : drag_.band;

            for (int i = first; i <= last; ++i)
            {
                const std::string name = bands_[(size_t) i].prefix + suffixOf (drag_.handle);
                float amount = 0.0f;
                switch (drag_.handle)
                {
                    case Handle::upper:
                    case Handle::lower:      amount = -dy * 80.0f / h; break;
                    case Handle::upperRatio: amount =  dy * 0.6f / h;  break;
                    case Handle::lowerRatio: amount = -dy * 0.6f / h;  break;
                    default: break;
                }
                fxview::nudge (proc_, name, amount);
                if (moddrag::traceEnabled() && isShowing())
                    moddrag::trace ("fxcomp  nudge " + juce::String (name)
                                    + "  by " + juce::String (amount, 3)
                                    + "  now " + juce::String (engineRawValue (proc_, name), 3));
            }

            //  A threshold may not cross its partner: the pair is one gate and a
            //  picture with them swapped draws nothing. Vital pushes the other
            //  one along (compressor_editor.cpp:560-600) rather than refusing
            //  the drag, and refusing it would leave the line stuck under the
            //  hand with no explanation.
            if (drag_.handle == Handle::upper || drag_.handle == Handle::lower)
            {
                for (int i = first; i <= last; ++i)
                {
                    const auto& b = bands_[(size_t) i];
                    const float up = engineRawValue (proc_, b.prefix + "upper_threshold");
                    const float lo = engineRawValue (proc_, b.prefix + "lower_threshold");
                    if (up >= lo)
                        continue;

                    const bool movedUpper = drag_.handle == Handle::upper;
                    fxview::nudge (proc_, b.prefix + (movedUpper ? "lower_threshold" : "upper_threshold"),
                                   movedUpper ? up - lo : lo - up);
                }
            }

            syncFromEngine();
        }

        std::string gatePrefix_;
        std::vector<Band> bands_;
        Settings shown_;

        // in/out per band, already smoothed, in dB. Fixed at three because the
        // engine's compressor is three bands and the panels above are too.
        float lvl_[3][2] { { -80.0f, -80.0f }, { -80.0f, -80.0f }, { -80.0f, -80.0f } };
        bool lvlInited_ = false;

        Hit hover_, drag_;
        fxdrag::Pull pull_;
    };

    // ---- what the distortion does to a wave ---------------------------------
    //
    //  Vital's DistortionViewer (distortion_section.cpp:30-86) plots the
    //  transfer curve: the input swept across the plot, the shaper's answer up
    //  it. It is also the one FX picture vital lets you pull, the vertical travel
    //  being the drive (distortion_section.cpp:92-102) - and the only one whose
    //  two axes are not two parameters, which is why its gesture is single-axis.
    //
    //  The six shapers are vital::Distortion's, taken line for line from
    //  synthesis/effects/distortion.cpp:31-93, and so is the drive each one
    //  measures the knob on: four read it as dB, a bit crush reads it as a step
    //  size and a downsample as a period, and those two have their own scales
    //  (distortion.h:55-85). Taken rather than approximated, because a picture of
    //  a shaper that is not the shaper is worse than no picture.
    //
    //  `type` reaches the engine as the distortion's own type control
    //  (synthesis/modules/distortion_module.cpp:35-41), so the six indices here
    //  are vital's order and not a renumbering.
    // ---- the comb (FLAN) and the phaser (PHAS) -------------------------------
    //
    // Both draw the shader's own curve through filterdraw::combResponseDb /
    // phaserResponseDb, on the shader's own axes - and that is worth saying out
    // loud, because both axes differ from every other picture on this page.
    // Vertically: -30..+20 dB (shaders.cpp:51-52), not the page's -48..+24.
    // Horizontally: position.x, an axis the shader slides rather than a
    // frequency, so each class below writes out how a pixel becomes that x.
    //
    // Three of the flanger's four uniforms are constants, because vital's own
    // setupFilterState hardcodes midi_cutoff 0 and pass_blend 1 and leaves
    // style 0 (flanger_section.cpp:131-136); on those, the comb filter's
    // setupFilter gives low gain 1, high gain 1 and cutoffs 0 and -48 midi
    // notes (comb_filter.cpp:142-199, kNotesPerOctave 12). So FEEDBACK is the
    // only thing that moves the comb's shape and the delay frequency is the
    // only thing that moves it sideways - which is exactly what the two knobs
    // beside the picture would suggest.
    class FxCombView : public EngineView
    {
    public:
        FxCombView (ErraSynthAudioProcessor& proc, Accent accent)
            : EngineView (proc, accent)
        {
            setCaptionVisible (false);
            setIdleTip ("The comb the flanger makes, from its own feedback and delay frequency");
            syncFromEngine();
        }

        //  Editable from the two numbers the comb is solved out of. Across is
        //  `flanger_center`: flanger_module.cpp turns it into a delay with
        //  `1/midiNoteToFrequency(center)` and then publishes `1/delay`, which
        //  is the frequency this picture is drawn against - so one unit of the
        //  knob is one unit of tooth movement.
        //
        //  Down is `flanger_mod_depth`, and it used to be `flanger_feedback`.
        //  That was the wrong second axis for what this picture is *for*: the
        //  comb moves, and how far it moves is the one thing a person watching
        //  it wants to change. Feedback only makes the notches deeper - a
        //  reading you take once and then leave alone - while depth is the
        //  gesture you actually reach for while the thing is sweeping. Feedback
        //  moved to the wheel, where the Q of the EQ's bands already lives.
        //
        //  Neither axis is the rate. `flanger_frequency` is the LFO's speed in
        //  seconds (flanger_module.cpp:41-42 folds it into the tempo sync), it
        //  does not appear in the comb at all, and the sync switch therefore
        //  cannot take this gesture away - which is why the shift view needs a
        //  gate and this one does not.
        void setEditable (bool on) override
        {
            EngineView::setEditable (on);
            setIdleTip (on ? "Drag the dot for the centre frequency and how far the comb"
                             " sweeps; wheel for feedback"
                           : "The comb the flanger makes, from its own feedback and delay frequency");
        }

        //  One dot, because the comb is solved out of one delay: its teeth all
        //  move together. Across is where `flanger_center` sits in its range and
        //  up is `flanger_mod_depth`, so the dot's two coordinates are the two
        //  numbers the gesture writes - not a landmark on the curve, which would
        //  be a third thing to keep in step with the drawing.
        void rebuildGrabs() override
        {
            if (! editable() || plot_.getWidth() < 8.0f)
            {
                setGrabs ({});
                return;
            }

            const float t = fxview::normOf (proc_, "flanger_center");
            const float x = plot_.getX() + plot_.getWidth() * t;

            //  On the curve, not at the height of the number. The comb is solved
            //  out of the parameters, so a dot floating beside the teeth reads as
            //  an unrelated mark; sitting on the curve, it says "this is the
            //  reading you are about to move". The same formula the drawing
            //  uses, so the two cannot come apart.
            //
            //  Depth does not appear in that formula - it is how far the whole
            //  shape travels, not the shape - so the dot stays on the curve while
            //  it moves, and the *sweep line* drawn beside it is what changes
            //  length. That is the honest reading: the curve is where the comb
            //  is right now, the line is the road it is walking.
            const double midi = shown_.delayMidi;
            const double px = (double) x - (double) plot_.getX();
            const double shaderX = 2.0 * px / (double) juce::jmax (1.0f, plot_.getWidth())
                                   - midi / 64.0 - 1.0;
            const double db = filterdraw::combResponseDb (
                shaderX, 0.5, 0.0, shown_.resonance, 1.0, shown_.mix, 1.0, 1.0, 0.0, -48.0);
            const float y = fxview::yForShaderDb (plot_, db);

            setGrabs ({ { { x, y }, { "flanger_center", "flanger_mod_depth" },
                          "flanger_center", "centre frequency" } });
        }

        bool moveGrab (int h, juce::Point<int> delta) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;

            if (! fxdrag::apply (grabs()[(size_t) h].axes, delta, plot_, proc_))
                return false;

            if (moddrag::traceEnabled())
            {
                const float w = juce::jmax (1.0f, plot_.getWidth());
                const float hh = juce::jmax (1.0f, plot_.getHeight());
                moddrag::trace ("combdrag  dx " + juce::String (delta.x)
                                + "  dy " + juce::String (delta.y)
                                + "  w " + juce::String ((int) w)
                                + "  h " + juce::String ((int) hh)
                                + "  center " + juce::String (engineRawValue (proc_, "flanger_center"), 2)
                                + "  depth " + juce::String (engineRawValue (proc_, "flanger_mod_depth"), 4));
            }

            return true;
        }

        //  The feedback on the wheel, the same place the EQ put its Q. It is the
        //  notch depth: a reading you set once, and one that has no second
        //  direction to be dragged in.
        bool wheelGrab (int h, int steps) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;

            if (! fxview::nudge (proc_, "flanger_feedback", (float) steps * 0.05f))
                return false;

            syncFromEngine();
            return true;
        }

        juce::String handleTip (int h) override
        {
            return h == 0 ? juce::String ("wheel for feedback") : juce::String();
        }

        void syncFromEngine() override
        {
            const Settings s = read();

            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxcomb  feedback " + juce::String (s.feedback, 4)
                                + "  resonance " + juce::String (s.resonance, 4)
                                + "  depth " + juce::String (s.modDepth, 4)
                                + "  mix " + juce::String (s.mix, 3)
                                + "  delay_hz " + juce::String (s.delayHz, 2)
                                + "  midi " + juce::String (s.delayMidi, 3)
                                + "  running " + juce::String (s.running ? 1 : 0));

            if (s.sameAs (shown_))
                return;
            shown_ = s;
            rebuildGrabs();
            repaint();
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 8.0f || r.getHeight() < 8.0f)
                return;

            // flanger_section.cpp:181-189, solved for the shader's x. vital
            // draws point i at 3W*i/(N-1) + offset with the vertex reading
            // 6*i/(N-1) - 4, and offset = midi*(W/128) - 1.5W:
            //
            //     shaderX(p) = 2p/W - midi/64 - 1
            const double midi = shown_.delayMidi;
            auto shaderX = [&] (double p) { return 2.0 * p / (double) r.getWidth() - midi / 64.0 - 1.0; };

            juce::Path p;
            const int steps = juce::jmax (32, (int) r.getWidth());
            for (int i = 0; i <= steps; ++i)
            {
                const double px = (double) i / (double) steps * (double) r.getWidth();
                const double db = filterdraw::combResponseDb (
                    shaderX (px), 0.5, 0.0, shown_.resonance, 1.0, shown_.mix,
                    1.0, 1.0, 0.0, -48.0);
                const float x = r.getX() + (float) px;
                const float y = fxview::yForShaderDb (r, db);
                if (i == 0)
                    p.startNewSubPath (x, y);
                else
                    p.lineTo (x, y);
            }

            g.setColour (accent_.base.withAlpha (shown_.running ? 0.95f : 0.45f));
            g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));

            fxview::drawShaderGrid (g, r);

            if (! grabs().empty())
            {
                //  The road the comb walks. `mod_depth` scales the delay by
                //  1 ± depth (flanger_module.cpp:70-73), and a delay shorter by
                //  that factor moves every tooth to a higher frequency - which
                //  is leftward here, because the curve is drawn against
                //  1/delay. So the two ends sit at ±12·log2(mod) midi, and one
                //  midi is 128/W of this picture's width (shaderX carries
                //  midi/64, and a half-width is one shader unit).
                //
                //  A line rather than two more curves: three combs overlaid at
                //  two-hundred-odd teeth are one grey smear, and the teeth of a
                //  flanger are exactly what the line stands in for.
                const float depth = juce::jlimit (0.0f, 0.9f, shown_.modDepth);
                const float w = juce::jmax (1.0f, r.getWidth());
                const float outL = (float) (12.0 * std::log2 (1.0 / (1.0 - depth))) * w / 128.0f;
                const float outR = (float) (12.0 * std::log2 (1.0 + depth)) * w / 128.0f;
                const auto at = grabs()[0].at;
                const float l = juce::jmax (r.getX() + 2.0f, at.x - outL);
                const float rr = juce::jmin (r.getRight() - 2.0f, at.x + outR);

                if (depth > 0.002f && rr - l > 6.0f)
                {
                    //  Readable without hover, because it is information rather
                    //  than an affordance: the dot says "here", this says "and
                    //  it does not stay here". The end caps are 10px so the two
                    //  extremes read as a span instead of as a line that happens
                    //  to stop.
                    g.setColour (accent_.base.withAlpha (hovered() == 0 ? 0.70f : 0.45f));
                    g.drawHorizontalLine ((int) at.y, l, rr);
                    g.fillRect (juce::Rectangle<float> (l, at.y - 5.0f, 1.5f, 10.0f));
                    g.fillRect (juce::Rectangle<float> (rr - 1.5f, at.y - 5.0f, 1.5f, 10.0f));
                }

                fxview::drawHandle (g, at, accent_.base, hovered() == 0);
            }

            // Last, so it sits over the grid. These two views used to say the
            // bypass in dimming alone - the curve drops to 45% and the grid
            // stays - which on a comb's flat line is the same picture as "depth
            // turned down". The word is the same word the other eight pictures
            // use, at the same size.
            if (! shown_.running)
                fxview::drawBypassed (g, r);
        }

    private:
        struct Settings
        {
            float feedback = 0.0f, resonance = 0.0f, mix = 1.0f, delayHz = 0.0f, delayMidi = 0.0f;
            //  How far the delay travels either side of the centre: the second
            //  axis now, and the reason the sweep line exists - it is the only
            //  thing on this picture that says the comb is moving rather than
            //  just where it stopped.
            float modDepth = 0.0f;
            bool running = true;

            bool sameAs (const Settings& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-3f; };
                return near (feedback, o.feedback) && near (resonance, o.resonance)
                    && near (mix, o.mix) && near (delayMidi, o.delayMidi)
                    && near (modDepth, o.modDepth)
                    && running == o.running;
            }
        };

        static constexpr float kMidi0Hz = 8.175798915643707f;

        static float midiForHz (float hz)
        {
            return 12.0f * std::log2 (juce::jmax (1.0e-3f, hz) / kMidi0Hz);
        }

        Settings read() const
        {
            Settings s;
            s.running = fxview::running (proc_, "flanger_");
            s.feedback = fxview::liveValue (proc_, "flanger_", "flanger_feedback");
            s.mix = juce::jlimit (0.0f, 1.0f,
                                  fxview::liveValue (proc_, "flanger_", "flanger_dry_wet"));
            s.delayHz = fxview::statusValue (proc_, "flanger_delay_frequency");
            s.modDepth = juce::jlimit (0.0f, 1.0f,
                                       fxview::liveValue (proc_, "flanger_", "flanger_mod_depth"));

            // comb_filter.cpp:144-148 with kMaxFeedback 1. The sqrt is the
            // engine's own normalisation, not a fudge: it is what makes the
            // drawn notch depth match the audible one.
            const float percent = juce::jlimit (0.0f, 1.0f, s.feedback * 0.5f + 0.5f);
            float fb = -1.0f + percent * 2.0f;
            fb /= std::sqrt (std::abs (fb) + 0.00001f);
            s.resonance = juce::jlimit (-0.99f, 0.99f, fb);
            s.delayMidi = midiForHz (s.delayHz);
            return s;
        }

        Settings shown_;
    };

    // The phaser's picture is the other way round: its four shaping numbers all
    // come from parameters (phaser_filter.cpp:59-73 is four lines of them), and
    // its horizontal position is the phaser's own cutoff, which the engine
    // publishes as a midi note. Its style is not a parameter of the effect, so
    // vital reads it as the default 0 - which is k12Db, which is db24 = 0.
    class FxPhaserView : public EngineView
    {
    public:
        FxPhaserView (ErraSynthAudioProcessor& proc, Accent accent)
            : EngineView (proc, accent)
        {
            setCaptionVisible (false);
            setIdleTip ("The all-pass notches the phaser makes, from its own frequency and feedback");
            syncFromEngine();
        }

        //  Draggable from the same two numbers the curves are drawn from, and
        //  no third: `phaser_center` is where the notches sit across (the
        //  engine's cutoff status is a midi note, and center is the parameter
        //  that writes it), `phaser_feedback` is how deep they cut. The rate is
        //  the RATE group above and appears nowhere in this picture, so unlike
        //  the shift view there is no gate to read - the curve is a shape, not a
        //  value, and a bypassed phaser still has these two numbers.
        void setEditable (bool on) override
        {
            EngineView::setEditable (on);
            setIdleTip (on ? "Drag the dot for the centre frequency and the feedback"
                           : "The all-pass notches the phaser makes, from its own frequency and feedback");
        }

        //  ---- the head row ---------------------------------------------------
        //  The two *lists* the drawer used to hold - `phaser_sync` and
        //  `phaser_tempo` - live here now, for the reason the delay's five did
        //  (delayLayout(), PanelLayouts.h): a list is a thing a picture can say
        //  and a grid can only spell out, and the two cells they free are two
        //  columns of drawer the picture gets back. `phaser_frequency` stays a
        //  dial: it is a continuous rate, and the head row shows what that rate
        //  *is* while the tap is free rather than a second handle for it.
        //
        //  The band's copy only. The card's copy is 89px wide, where a chip
        //  would be most of the picture - the same rule the delay and the
        //  distortion follow.
        static constexpr float kHeaderH = 18.0f;

        void resized() override
        {
            EngineView::resized();          // lays out plot_, calls rebuildGrabs

            header_ = {};
            if (editable())
            {
                header_ = plot_.removeFromTop (kHeaderH);
                layoutChips();
                rebuildGrabs();             // the dot stands on a shorter plot now

                //  Proved from inside, because this machine's pointer has not
                //  reached the app's components since 2026-11-15: that each chip
                //  answers for its own centre, and that picking a division while
                //  the tap is free switches it to Tempo - the side effect that
                //  is exactly the kind to go quietly missing.
                if (! selftest_ && std::getenv ("ERRA_FX_SELFTEST") != nullptr
                    && ! chips_.empty())
                {
                    selftest_ = true;

                    int hits = 0, live = 0;
                    for (int i = 0; i < (int) chips_.size(); ++i)
                    {
                        if (! chips_[(size_t) i].param.empty())
                            ++live;
                        if (chipAt (chips_[(size_t) i].box.getCentre()) == i)
                            ++hits;
                    }

                    proc_.setControlValue ("phaser_sync", (vital::mono_float) 0);
                    syncFromEngine();
                    applyChoice ("phaser_tempo", 8);            // 1/4
                    const int syncNow  = juce::roundToInt (engineRawValue (proc_, "phaser_sync"));
                    const int tempoNow = juce::roundToInt (engineRawValue (proc_, "phaser_tempo"));
                    syncFromEngine();

                    moddrag::trace ("fxphashead chips " + juce::String ((int) chips_.size())
                                    + "  live " + juce::String (live)
                                    + "  hits " + juce::String (hits)
                                    + "  free+1/4 -> sync " + juce::String (syncNow)
                                    + " tempo " + juce::String (tempoNow));
                }
            }
        }

        //  Same dot, same two numbers: `phaser_center` across (the engine
        //  publishes the notches' position as a midi note, and centre is the
        //  parameter that writes it) and `phaser_feedback` up, which is how deep
        //  they cut. `phaser_blend` moves the three notch orders but neither of
        //  the axes, so it stays on its dial.
        void rebuildGrabs() override
        {
            //  Same rule as FxDistortionView's: a bypassed pedal shows no
            //  handles. The dot sits on the picture's centreline and the word
            //  `drawBypassed()` writes is centred there too, so an off phaser
            //  drew a dot inside the word.
            if (! editable() || ! shown_.running || plot_.getWidth() < 8.0f)
            {
                setGrabs ({});
                return;
            }

            const float t = fxview::normOf (proc_, "phaser_center");
            const float x = plot_.getX() + plot_.getWidth() * t;

            //  On the curve, for the same reason the comb's dot is: the notches
            //  are solved out of these two numbers, and a dot beside them is a
            //  mark with no relation to the picture it sits on.
            const double db = filterdraw::phaserResponseDb (
                2.0 * (double) t - 1.0, shown_.cutoffNote, shown_.resonance, 0.0,
                shown_.peak1, shown_.peak3, shown_.peak5, shown_.mix);
            const float y = fxview::yForShaderDb (plot_, db);

            setGrabs ({ { { x, y }, { "phaser_center", "phaser_feedback" },
                          "phaser_center", "centre frequency" } });
        }

        bool moveGrab (int h, juce::Point<int> delta) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;
            return fxdrag::apply (grabs()[(size_t) h].axes, delta, plot_, proc_);
        }

        //  A press on the head row is the row's. Without this it falls through to
        //  the plot's own grab test and starts a drag on the dot - which is the
        //  one thing a chip must not do, the same note the distortion's head row
        //  carries.
        void mouseDown (const juce::MouseEvent& e) override
        {
            const int i = chipAt (e.position.toFloat());
            if (i >= 0)
            {
                openList (chips_[(size_t) i].param, chips_[(size_t) i].box);
                return;
            }

            EngineView::mouseDown (e);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            EngineView::mouseMove (e);

            const int i = chipAt (e.position.toFloat());
            if (i != hot_)
            {
                hot_ = i;
                repaint (header_.toNearestInt());
            }

            if (i >= 0)
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void mouseExit (const juce::MouseEvent& e) override
        {
            EngineView::mouseExit (e);

            if (hot_ >= 0)
            {
                hot_ = -1;
                repaint (header_.toNearestInt());
            }
        }

        //  A chip is a control, so a modulator dragged onto it lands on the
        //  parameter it names - the contract the cell it replaces had.
        std::string destinationAt (juce::Point<int> pos) const override
        {
            const int i = chipAt (pos.toFloat());
            return i >= 0 ? chips_[(size_t) i].param : EngineView::destinationAt (pos);
        }

        void syncFromEngine() override
        {
            const Settings s = read();

            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxphas  cutoff_note " + juce::String (s.cutoffNote, 3)
                                + "  resonance " + juce::String (s.resonance, 4)
                                + "  peak1 " + juce::String (s.peak1, 3)
                                + "  peak3 " + juce::String (s.peak3, 3)
                                + "  peak5 " + juce::String (s.peak5, 3)
                                + "  mix " + juce::String (s.mix, 3)
                                + "  running " + juce::String (s.running ? 1 : 0));

            if (s.sameAs (shown_))
            {
                //  A patch load can change the row's shape without changing
                //  anything this view draws on the plot, so the early return is
                //  not allowed to skip the check. See RowKey.
                if (! header_.isEmpty() && shapeKey() != rowKey_)
                {
                    layoutChips();
                    //  Nor the repaint: the row is painted from `chips_`, and
                    //  this branch returns before the repaint at the bottom of
                    //  the function. Measured 2026-11-17 with a control-port
                    //  write of `phaser_sync` - the trace said FREE while the
                    //  picture still drew TEMPO, i.e. the labels lagged exactly
                    //  one state change and only caught up when something else
                    //  forced a full repaint.
                    repaint();
                }
                return;
            }
            shown_ = s;

            //  The row exists in two other events besides `resized()` - a chip's
            //  own choice and a patch (or control-port) write - and neither
            //  resizes anything, so the shape key is what rebuilds it. Same
            //  mechanism and same reason as FxDelayView's (measured there
            //  2026-11-17: `delay_style = 1` left the row saying MONO with three
            //  hit boxes for a six-chip row, and `chipAt` answers by box, so the
            //  next press landed on the neighbour).
            if (! header_.isEmpty() && shapeKey() != rowKey_)
                layoutChips();

            rebuildGrabs();
            repaint();
        }

        //  What the row's geometry is a function of, and nothing else: `sync`
        //  (a free tap shows a rate reading where a synced one shows a division)
        //  and the division's *name*, because a chip's width is its word. The
        //  centre, the feedback and the blend are drawn on the plot, so a
        //  modulated centre must not re-lay the row out at 30Hz.
        struct RowKey
        {
            int sync = -1, tempo = -1;

            bool operator!= (const RowKey& o) const
            {
                return sync != o.sync || tempo != o.tempo;
            }
        };

        RowKey shapeKey() const
        {
            RowKey k;
            k.sync  = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, "phaser_sync")));
            k.tempo = juce::roundToInt (engineRawValue (proc_, "phaser_tempo"));
            return k;
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 8.0f || r.getHeight() < 8.0f)
                return;

            //  Above `r`, never over it: resized() took the head row out of
            //  plot_ before the curve was placed, so the two share no pixel.
            drawHeader (g);

            // This one needs no solving: vital's line_data_ x is 2t-1 over the
            // whole width (phaser_section.cpp:50), so the shader's x is just the
            // plot's own -1..1.
            juce::Path p;
            const int steps = juce::jmax (32, (int) r.getWidth());
            for (int i = 0; i <= steps; ++i)
            {
                const double t = (double) i / (double) steps;
                const double db = filterdraw::phaserResponseDb (
                    2.0 * t - 1.0, shown_.cutoffNote, shown_.resonance, 0.0,
                    shown_.peak1, shown_.peak3, shown_.peak5, shown_.mix);
                const float x = r.getX() + (float) (t * (double) r.getWidth());
                const float y = fxview::yForShaderDb (r, db);
                if (i == 0)
                    p.startNewSubPath (x, y);
                else
                    p.lineTo (x, y);
            }

            g.setColour (accent_.base.withAlpha (shown_.running ? 0.95f : 0.45f));
            g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));

            fxview::drawShaderGrid (g, r);

            if (! grabs().empty())
                fxview::drawHandle (g, grabs()[0].at, accent_.base, hovered() == 0);

            // Last, so it sits over the grid. These two views used to say the
            // bypass in dimming alone - the curve drops to 45% and the grid
            // stays - which on a comb's flat line is the same picture as "depth
            // turned down". The word is the same word the other eight pictures
            // use, at the same size.
            if (! shown_.running)
                fxview::drawBypassed (g, r);
        }

    private:
        //  ---- the head row's chips -------------------------------------------
        //  Same shape as FxDelayView's, deliberately: a chip is a control when
        //  `param` names one and a reading when it does not (an empty `param`
        //  gets no plate and `chipAt` skips it, so a reading can never be
        //  pressed or dragged onto).
        struct Chip
        {
            juce::Rectangle<float> box;
            std::string param;
            juce::String text;
        };

        void layoutChips()
        {
            chips_.clear();
            hot_ = -1;

            if (header_.getWidth() < 240.0f)
                return;

            const juce::Font font = osui::labelFont (fxview::kChipFont);
            const auto widthOf = [&font] (const juce::String& t)
            {
                return juce::GlyphArrangement::getStringWidth (font, t) + 16.0f;
            };

            const auto row = header_.reduced (3.0f, 1.0f);

            const int sync  = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, "phaser_sync")));
            const int tempo = juce::roundToInt (engineRawValue (proc_, "phaser_tempo"));

            std::vector<Chip> left;
            left.push_back ({ {}, "phaser_sync", syncWord (sync) });

            //  Free: the rate itself, as a reading. It is a word on the picture
            //  rather than a handle because the dial beside the picture still
            //  owns the gesture - the division of labour delayLayout() describes
            //  for its two free times.
            if (sync == 0)
                left.push_back ({ {}, {}, rateText() });
            else
                left.push_back ({ {}, "phaser_tempo", divisionWord ("phaser_tempo", tempo) });

            float x = row.getX();
            for (auto& c : left)
            {
                const float w = widthOf (c.text);
                c.box = { x, row.getY(), w, row.getHeight() };
                x += w + 5.0f;
            }

            chips_ = left;

            //  The values these boxes were built from, so the next tick can tell
            //  whether the row still describes the engine (see syncFromEngine).
            rowKey_ = shapeKey();

            if (moddrag::traceEnabled())
            {
                juce::String line ("fxphashead row " + header_.toString());
                for (auto& c : chips_)
                    line += "  [" + juce::String (c.param) + " '" + c.text + "'] "
                            + c.box.toString();
                moddrag::trace (line);
            }
        }

        //  -1 when the point is not on a *control* (a reading does not count).
        int chipAt (juce::Point<float> p) const
        {
            for (int i = 0; i < (int) chips_.size(); ++i)
                if (! chips_[(size_t) i].param.empty()
                    && chips_[(size_t) i].box.expanded (1.0f, 2.0f).contains (p))
                    return i;

            return -1;
        }

        void openList (const std::string& name, juce::Rectangle<float> box)
        {
            const auto* d = detailsFor (name);
            if (d == nullptr || d->string_lookup == nullptr)
                return;

            const int lo = juce::roundToInt (d->min);
            const int hi = juce::roundToInt (d->max);
            const int cur = juce::jlimit (lo, hi, juce::roundToInt (engineRawValue (proc_, name)));

            juce::PopupMenu menu;
            for (int v = lo; v <= hi; ++v)
                menu.addItem (v - lo + 1, juce::String (d->string_lookup[v]), true, v == cur);

            //  Anchored to the chip's own corner: a menu aligned to the whole
            //  view opens at the bottom of the picture, 115px below the thing
            //  that was pressed (ui/Menu.h's showBarMenu note).
            osui::menu::showAt (menu, *this,
                                localPointToGlobal (box.getBottomLeft().toInt()),
                                [safe = juce::Component::SafePointer<FxPhaserView> (this),
                                 name, lo] (int result)
                                {
                                    if (safe == nullptr || result <= 0)
                                        return;
                                    safe->applyChoice (name, lo + result - 1);
                                });
        }

        //  The write path, separate from the menu so the rule below can be
        //  exercised without a pointer (see the self-check in resized()).
        void applyChoice (const std::string& name, int value)
        {
            proc_.setControlValue (name, (vital::mono_float) value);

            //  A division picked while the tap is free switches it to Tempo, so
            //  the choice is audible on the click that made it.
            if (juce::String (name).endsWith ("tempo"))
            {
                const std::string syncName = name.substr (0, name.size() - 5) + "sync";

                if (juce::roundToInt (engineRawValue (proc_, syncName)) == 0)
                    proc_.setControlValue (syncName, (vital::mono_float) 1);
            }

            syncFromEngine();

            //  The row's shape is a function of `sync` - a free tap shows a rate
            //  reading where a synced one shows a division - so a choice is not
            //  done when the value is written. layoutChips() is not called here:
            //  syncFromEngine() compares the shape key on every tick and
            //  re-lays the row out when it moved, which also covers the two
            //  paths that never pass through this function (a patch load and a
            //  control-port write). One owner for the question, not three.
            repaint();
        }

        static juce::String syncWord (int sync)
        {
            switch (sync)
            {
                case 0:  return "FREE";
                case 1:  return "TEMPO";
                case 2:  return "DOTTED";
                case 3:  return "TRIPLET";
                default: return "FREE";
            }
        }

        //  Indexed by the parameter's *value*, not by its offset from min -
        //  `delay_tempo` runs 4..12 and that mistake cost all eight of its
        //  labels (2026-11-17). `phaser_tempo` runs 0..10, so the two agree
        //  here; the rule is kept because the table belongs to the parameter.
        static juce::String divisionWord (const std::string& name, int value)
        {
            const auto* d = detailsFor (name);
            if (d == nullptr || d->string_lookup == nullptr)
                return {};

            const int lo = juce::roundToInt (d->min);
            const int hi = juce::roundToInt (d->max);
            return juce::String (d->string_lookup[juce::jlimit (lo, hi, value)]);
        }

        //  `phaser_frequency` is an exponential *period* in seconds - vital's
        //  own unit string is " secs" - so the reading is a time, not a rate.
        //  The boundary at one second is the one FxReverbView uses: "3000 ms" is
        //  a number the reader has to divide.
        juce::String rateText() const
        {
            const float secs = std::pow (2.0f, engineRawValue (proc_, "phaser_frequency"));
            if (secs >= 1.0f)
                return juce::String (secs, 2) + " s";
            return juce::String (juce::roundToInt (secs * 1000.0f)) + " ms";
        }

        void drawHeader (juce::Graphics& g)
        {
            if (header_.getWidth() < 60.0f)
                return;

            g.setFont (osui::labelFont (fxview::kChipFont));

            for (int i = 0; i < (int) chips_.size(); ++i)
            {
                const auto& c = chips_[(size_t) i];
                const bool live = ! c.param.empty();
                const bool hot = live && i == hot_;

                //  A chip is a control of this pedal, so it wears this pedal's
                //  accent (fxview::drawChipPlate). The rate reading stays plain
                //  text with no plate: it cannot be pressed and must not look as
                //  if it can.
                fxview::drawChipPlate (g, c.box, accent_.base, live, hot);

                g.setColour (live ? osui::kBodyText
                                  : osui::kBodyText.withAlpha (0.55f));
                g.drawText (c.text, c.box.reduced (5.0f, 0.0f),
                            juce::Justification::centredLeft, false);
            }

            //  A hairline under the row: without it the chips float in the
            //  picture's own space and read as annotations on the notches.
            g.setColour (osui::kBody.withAlpha (0.10f));
            g.drawHorizontalLine ((int) header_.getBottom(), header_.getX(), header_.getRight());
        }

        struct Settings
        {
            float cutoffNote = 0.0f, resonance = 0.0f, mix = 1.0f;
            float peak1 = 1.0f, peak3 = 0.0f, peak5 = 0.0f;
            bool running = true;

            bool sameAs (const Settings& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-3f; };
                return near (cutoffNote, o.cutoffNote) && near (resonance, o.resonance)
                    && near (mix, o.mix) && near (peak1, o.peak1)
                    && near (peak5, o.peak5) && running == o.running;
            }
        };

        Settings read() const
        {
            Settings s;
            s.running = fxview::running (proc_, "phaser_");
            // The status output is already a midi note - vital assigns it
            // straight into FilterState::midi_cutoff (phaser_section.cpp:139).
            s.cutoffNote = juce::jlimit (0.0f, 136.0f, fxview::statusValue (proc_, "phaser_cutoff"));
            s.resonance = juce::jlimit (0.0f, 1.0f,
                                        fxview::liveValue (proc_, "phaser_", "phaser_feedback"));
            s.mix = juce::jlimit (0.0f, 1.0f,
                                  fxview::liveValue (proc_, "phaser_", "phaser_dry_wet"));

            const float blend = juce::jlimit (0.0f, 2.0f,
                                              fxview::liveValue (proc_, "phaser_", "phaser_blend"));
            s.peak1 = juce::jlimit (0.0f, 1.0f, -blend + 1.0f);
            s.peak5 = juce::jlimit (0.0f, 1.0f, blend - 1.0f);
            s.peak3 = 1.0f - s.peak1 - s.peak5;
            return s;
        }

        Settings shown_;

        //  The head row and its chips. `header_` is empty on the card's copy,
        //  which is what keeps every consumer of `chips_` honest: no header, no
        //  chips, no hit boxes.
        juce::Rectangle<float> header_;
        std::vector<Chip> chips_;
        int hot_ = -1;
        bool selftest_ = false;
        RowKey rowKey_;                 // the values `chips_` was built from
    };

    // ---- SHIFT: the two channels' offsets -----------------------------------    //
    //  A frequency shifter is not a pitch shifter, and the difference is the
    //  whole sound: it adds a constant number of *hertz*, so a 100Hz partial
    //  moves as far as a 5kHz one and the result stops being harmonic. What the
    //  knobs beside this picture then decide is how the two channels differ - and
    //  that is something a picture can say exactly, because the engine's own code
    //  for it is five lines (frequency_shifter.cpp:248-259):
    //
    //    amount   = shift_hz                          (the signed offset)
    //    mirrored = amount * (1 - 2 * width)
    //    swapped  = direction > 0.5
    //    left_hz  = swapped ? mirrored : amount
    //    right_hz = swapped ? amount   : mirrored
    //
    //  So `width` is NOT a stereo width. It pulls one channel's offset from
    //  +shift_hz, *through zero*, to -shift_hz - the exact mirror. That is why
    //  this is drawn as two signed offsets against a common zero rather than as
    //  the textbook L/R spread bar a "width" knob usually gets: the textbook
    //  picture would be wrong, and wrong in the way that matters, because at
    //  width 0.5 the channel is not "narrow" - it is *unshifted*. A bar drawn
    //  from zero to the value says both of those things at once, since its length
    //  is the amount and its side is the sign.
    //
    //  One horizontal axis, two lanes: aligned at width 0, the lower bar at zero
    //  at width 0.5, and mirrored at width 1. The mirror is a tick, because
    //  nothing is ever *at* it unless width is 1 - it is there to be read towards.
    class FxShiftView : public EngineView
    {
    public:
        FxShiftView (ErraSynthAudioProcessor& proc, Accent accent, const std::string& gatePrefix)
            : EngineView (proc, accent), gatePrefix_ (gatePrefix)
        {
            setCaptionVisible (false);
            syncFromEngine();
        }

        // Across is the shift, because the horizontal axis *is* the shift
        // parameter: a bar moves exactly as far as one unit of the knob. Down is
        // the width - the only other knob this picture is about, and the one
        // whose effect the vertical gap between the lanes shows.
        void setEditable (bool on) override
        {
            EngineView::setEditable (on);
            setIdleTip (on ? "Drag across for the shift, up and down for the width"
                           : "The two channels' shift offsets, against a common zero and the "
                             "mirror the width pulls towards");
        }

        //  Two dots, one at the end of each lane, because the two bars are the
        //  two channels and both are caught by the same pair: the lanes differ by
        //  what `width` does, so either one is a fair place to take hold of it.
        static constexpr float kReadoutW = 78.0f;   // the drawing's own column

        void rebuildGrabs() override
        {
            //  Same rule as FxDistortionView's: a bypassed pedal shows no
            //  handles. Both dots sit on the same line through the middle of the
            //  picture, and `drawBypassed()` writes its word there.
            if (! editable() || ! shown_.running || plot_.getWidth() < 60.0f)
            {
                setGrabs ({});
                return;
            }

            //  The same carve the drawing makes - the right-hand column is the
            //  readout, not the axis - so a dot lands on the end of its own bar.
            const auto axis = plot_.withTrimmedRight (kReadoutW);
            const float zeroX = axis.getCentreX();
            const float halfW = juce::jmax (1.0f, axis.getWidth() * 0.5f - 2.0f);
            auto xFor = [&] (float n)
            {
                return zeroX + juce::jlimit (-1.0f, 1.0f, n) * halfW;
            };

            const float value = shown_.span;
            const float pulled = value * (1.0f - 2.0f * shown_.width);
            const float leftN = shown_.swapped ? pulled : value;
            const float rightN = shown_.swapped ? value : pulled;

            const float laneL = axis.getY() + axis.getHeight() * 0.30f;
            const float laneR = axis.getY() + axis.getHeight() * 0.72f;

            const fxdrag::Axes ax { gatePrefix_ + "shift", gatePrefix_ + "width" };
            const std::string reset = gatePrefix_ + "shift";

            setGrabs ({ { { xFor (leftN), laneL }, ax, reset, "shift" },
                        { { xFor (rightN), laneR }, ax, reset, "shift" } });
        }

        bool moveGrab (int h, juce::Point<int> delta) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;
            return fxdrag::apply (grabs()[(size_t) h].axes, delta, plot_, proc_);
        }

        void syncFromEngine() override
        {
            const Settings s = read();

            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxshift  span " + juce::String (s.span, 4)
                                + "  width " + juce::String (s.width, 4)
                                + "  full " + juce::String (s.fullHz, 3)
                                + "  swapped " + juce::String (s.swapped ? 1 : 0)
                                + "  leftHz " + juce::String (leftHz (s), 2)
                                + "  rightHz " + juce::String (rightHz (s), 2)
                                + "  running " + juce::String (s.running ? 1 : 0)
                                + "  plot " + juce::String ((int) plot_.getX()) + " "
                                + juce::String ((int) plot_.getY()) + " "
                                + juce::String ((int) plot_.getWidth()) + " "
                                + juce::String ((int) plot_.getHeight()));

            if (s.sameAs (shown_))
                return;
            shown_ = s;
            rebuildGrabs();
            repaint();
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 60.0f || r.getHeight() < 24.0f)
                return;

            // Before anything is carved off: `with*` returns a new rectangle but
            // `removeFrom*` eats the one it is called on, so by the time the
            // word is drawn below this `r` is the 11px strip left of the readout
            // column (89 - 78 on the card) and eight capitals have nowhere to
            // go - the size below is derived from the box, so a tiny box gives a
            // font at the 9px floor and a word far too wide for it, i.e. nothing.
            // Keeping a copy is the whole fix; the comment at the call site
            // saying "centred on the whole rect" was true of the intent and
            // false of the code.
            const auto whole = r;

            // The readout column is taken off the axis rather than drawn over it:
            // a bar that runs under its own number is a bar whose length cannot
            // be judged, and judging the length is the whole picture.
            auto axis = r.withTrimmedRight (kReadoutW);
            auto readout = r.removeFromRight (kReadoutW).reduced (5.0f, 0.0f);

            const float zeroX = axis.getCentreX();
            const float halfW = juce::jmax (1.0f, axis.getWidth() * 0.5f - 2.0f);
            auto xFor = [&] (float n)
            {
                return zeroX + juce::jlimit (-1.0f, 1.0f, n) * halfW;
            };

            const float laneL = axis.getY() + axis.getHeight() * 0.30f;
            const float laneR = axis.getY() + axis.getHeight() * 0.72f;
            const float barH = juce::jlimit (4.0f, 11.0f, axis.getHeight() * 0.17f);
            const float alpha = shown_.running ? 1.0f : 0.42f;

            // The grid every picture on this band draws: full scale at the two
            // ends, and zero. Zero is the bright one - it is the line the whole
            // reading is against.
            g.setColour (osui::kBody.withAlpha (0.18f));
            g.drawVerticalLine ((int) xFor (-1.0f), axis.getY(), axis.getBottom());
            g.drawVerticalLine ((int) xFor ( 1.0f), axis.getY(), axis.getBottom());
            g.setColour (osui::kBodyText.withAlpha (0.34f));
            g.drawVerticalLine ((int) zeroX, axis.getY(), axis.getBottom());

            // The mirror, and what the width pulls towards. Drawn even at width 0
            // - it is the destination, not the current value - but only when
            // there is a shift to mirror, since at zero it is the zero line.
            if (std::abs (shown_.span) > 1.0e-3f)
            {
                g.setColour (osui::kBodyText.withAlpha (0.28f));
                g.drawVerticalLine ((int) xFor (-shown_.span), axis.getY(), axis.getBottom());
            }

            const float value = shown_.span;                        // one channel, before the swap
            const float pulled = value * (1.0f - 2.0f * shown_.width);
            const float leftN = shown_.swapped ? pulled : value;
            const float rightN = shown_.swapped ? value : pulled;

            drawLane (g, axis, zeroX, laneL, barH, xFor (leftN), accent_.base, alpha,
                      "L", readout, readout.getY(), leftHz (shown_));
            drawLane (g, axis, zeroX, laneR, barH, xFor (rightN), accent_.tip, alpha,
                      "R", readout, readout.getBottom() - 13, rightHz (shown_));

            // What "the two channels are the same" looks like. With width 0 the
            // bars are one bar, and saying so beats leaving the reader to notice
            // that the two lanes happen to agree.
            if (std::abs (leftN - rightN) < 1.0e-3f && std::abs (value) > 1.0e-3f)
            {
                g.setColour (osui::kOffText.withAlpha (alpha));
                g.setFont (osui::labelFont (8.5f));
                g.drawText ("both channels", axis.toNearestInt(),
                            juce::Justification::centredTop, false);
            }

            // Centred on the whole rect rather than on the axis: the axis is the
            // narrow strip left of the 78px readout column, and a word put there
            // is squeezed to nothing - which is what `r` has become by now, the
            // reason this passes `whole`. At the middle of the rect it lands
            // between the two lanes (30% and 72% of the height) and therefore
            // touches neither the bars nor the two readouts.
            if (! shown_.running)
                fxview::drawBypassed (g, whole);

            for (int i = 0; i < (int) grabs().size(); ++i)
                fxview::drawHandle (g, grabs()[(size_t) i].at, accent_.base, hovered() == i);
        }

    private:
        struct Settings
        {
            // The shift parameter itself, -1..1. It is also the full-scale
            // fraction, which is why no conversion is needed to place a bar.
            float span = 0.0f;
            float width = 0.0f;
            float fullHz = 1024.0f;      // 2 ^ range, for the readouts only
            bool swapped = false;
            bool running = true;

            bool sameAs (const Settings& o) const
            {
                auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-4f; };
                return near (span, o.span) && near (width, o.width)
                    && near (fullHz, o.fullHz) && swapped == o.swapped
                    && running == o.running;
            }
        };

        Settings read() const
        {
            Settings s;
            s.running = fxview::running (proc_, gatePrefix_);
            s.span = juce::jlimit (-1.0f, 1.0f,
                                   fxview::liveValue (proc_, gatePrefix_, gatePrefix_ + "shift"));
            s.width = juce::jlimit (0.0f, 1.0f,
                                    fxview::liveValue (proc_, gatePrefix_, gatePrefix_ + "width"));
            // `range` is stored as log2(hz), not hz - synth_parameters.cpp:192 has
            // it at -3.321928..14.287712, which is 0.1Hz to 20kHz.
            const float range = juce::jlimit (-3.321928f, 14.287712f,
                                              fxview::liveValue (proc_, gatePrefix_,
                                                                 gatePrefix_ + "range"));
            s.fullHz = std::pow (2.0f, range);
            s.swapped = fxview::liveValue (proc_, gatePrefix_,
                                           gatePrefix_ + "direction") > 0.5f;
            return s;
        }

        static float leftHz (const Settings& s)
        {
            return (s.swapped ? s.span * (1.0f - 2.0f * s.width) : s.span) * s.fullHz;
        }

        static float rightHz (const Settings& s)
        {
            return (s.swapped ? s.span : s.span * (1.0f - 2.0f * s.width)) * s.fullHz;
        }

        // Hz to a short string. Not fxview::hzText(): that one rounds to whole
        // hertz, and this effect's range starts at a tenth of one - so a knob
        // turned to the bottom would read "0 Hz" rather than "0.1 Hz".
        static juce::String hzLabel (float hz)
        {
            const float a = std::abs (hz);
            const juce::String sign = hz < -5.0e-3f ? "-" : (hz > 5.0e-3f ? "+" : " ");
            if (a >= 1000.0f)  return sign + juce::String (a / 1000.0f, 2) + " kHz";
            if (a >= 10.0f)    return sign + juce::String (a, 0) + " Hz";
            if (a >= 0.5f)     return sign + juce::String (a, 1) + " Hz";
            return sign + juce::String (a, 2) + " Hz";
        }

        static void drawLane (juce::Graphics& g, juce::Rectangle<float> lane, float zeroX,
                              float laneY, float barH, float x, juce::Colour colour, float alpha,
                              const juce::String& tag, juce::Rectangle<float> readout, float textY,
                              float hz)
        {
            const float top = laneY - barH * 0.5f;

            // The lane's own track, full width, so an empty lane reads as "this
            // channel is at zero" rather than as a row that failed to draw.
            g.setColour (osui::kBody.withAlpha (0.10f * alpha));
            g.fillRoundedRectangle (lane.getX(), top, lane.getWidth(), barH, barH * 0.5f);

            const float from = juce::jmin (zeroX, x);
            const float to   = juce::jmax (zeroX, x);
            g.setColour (colour.withAlpha (0.85f * alpha));
            g.fillRoundedRectangle (from, top, juce::jmax (barH, to - from), barH, barH * 0.5f);

            // The cap, so a value of zero is a mark at the centre instead of a
            // lane with nothing in it.
            const float capW = 3.0f;
            g.setColour (colour.withAlpha (alpha));
            g.fillRoundedRectangle (x - capW * 0.5f, top - 1.0f, capW, barH + 2.0f, 1.0f);

            g.setColour (osui::kBodyText.withAlpha (0.85f * alpha));
            g.setFont (osui::labelFont (9.5f));
            g.drawText (tag + "  " + hzLabel (hz),
                        juce::Rectangle<float> (readout.getX(), textY, readout.getWidth(), 13.0f)
                            .toNearestInt(),
                        juce::Justification::centredLeft, false);
        }

        std::string gatePrefix_;
        Settings shown_;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FxShiftView)
    };

    class FxDistortionView : public EngineView
    {
    public:
        FxDistortionView (ErraSynthAudioProcessor& proc, Accent accent,
                          const std::string& gatePrefix)
            : EngineView (proc, accent), gatePrefix_ (gatePrefix)
        {
            setCaptionVisible (false);
            setIdleTip ("What this distortion does to a wave, from its own settings");
            syncFromEngine();
        }

        //  The one gesture this picture has, and where it lives.
        //
        //  It used to be a dot riding the curve at 75% of the width, and that is
        //  the thing that felt wrong when it was tried: the dot's height was the
        //  curve's *output* at a fixed input, and for four of the six shapers
        //  that output wraps as the drive rises. Measured across the whole 60 dB
        //  range: Linear Fold reverses 8 times (a 48px jump in one step), Sine
        //  Fold 8 (59px), Bit Crush 29 (18px), Down Sample 14 (58px). So while
        //  the hand moved one way the dot teleported back and forth, and near
        //  the top of the range it pinned to the edge and stopped saying
        //  anything at all.
        //
        //  The handle therefore stops being a point of the curve and becomes a
        //  **rail on the centre line**, whose height *is* the drive: the bottom
        //  of the rail is the parameter's minimum, the top its maximum, one
        //  monotonic quantity that all six shapers share. The curve still
        //  redraws underneath, so the picture keeps saying what the drive does;
        //  the rail says how much, and it says it the same way for every type.
        void setEditable (bool on) override
        {
            EngineView::setEditable (on);

            //  The head row exists only on the copy that can be used, so the
            //  layout has to be redone when that changes: a band that took this
            //  view over after it was sized would otherwise keep a full-height
            //  plot and no row.
            resized();

            //  Up-down, on a rail: the cursor is the promise that the horizontal
            //  half of a drag is going to be thrown away.
            if (on)
                setMouseCursor (juce::MouseCursor::UpDownResizeCursor);

            setIdleTip (on ? "Drag the centre line up and down for the drive - its height is the drive."
                             " The wash over the picture is the filter: the grip on its foot slides"
                             " sideways with the corner, and the wheel over it sharpens it."
                             " The top row picks the shaper and switches the filter before or after it"
                           : "What this distortion does to a wave, from its own settings");
        }

        //  Where the rail sits: the plot's full height less a margin, so the puck
        //  is never cut in half at either end of the range.
        //
        //  Two handles, in one picture. Handle 0 is the drive rail on the transfer
        //  curve; handle 1 is the filter's corner on the picture's foot, and since
        //  2026-11-18 that drag is horizontal only - the resonance went to the
        //  wheel and the drawer dial, because the vertical axis up here is the
        //  rail's.
        void rebuildGrabs() override
        {
            //  A bypassed pedal has no handles, and that is a ruling rather than
            //  a preference (2026-11-18): the rail puck sits on the picture's
            //  centreline, `drawBypassed()` centres the word there too, so the
            //  off state read `BY⊙ASS` - the handle landed between the Y and the
            //  A. Measured by zooming the 2x band crop.
            //
            //  Cleared here rather than skipped at the two draw sites, because
            //  this also takes the rail out of the hit test: an invisible handle
            //  that still takes a drag is worse than one that is merely ugly.
            //  Turning the pedal back on changes `on`, so `sameAs()` fails on the
            //  next sync and the handles come back by the ordinary path.
            if (! editable() || ! shown_.on || plot_.getWidth() < 8.0f || plot_.getHeight() < 8.0f)
            {
                setGrabs ({});
                return;
            }

            railTop_    = plot_.getY() + kRailInset;
            railBottom_ = plot_.getBottom() - kRailInset;

            std::vector<Grab> next;
            next.push_back ({ { plot_.getCentreX(), yForDrive (shown_.driveDb) },
                              { {}, gatePrefix_ + "drive" },
                              gatePrefix_ + "drive", "drive" });

            //  Only when the filter is in the chain. A handle on a filter the
            //  engine is not running is a control that moves a number nobody can
            //  hear, and the layer says why it is inert by not being drawn at
            //  all.
            if (layer_.getWidth() > 8.0f && filterInChain())
                next.push_back ({ cornerPoint(),
                                  { {}, gatePrefix_ + "filter_cutoff" },
                                  gatePrefix_ + "filter_cutoff", "filter_cutoff" });

            setGrabs (next);
        }

        //  A rail is grabbed anywhere up and down it, not within 12px of a point:
        //  the thing the hand is aiming at is the line, and the line is 97px
        //  tall in a 113px picture. Written as a strip rather than by turning on
        //  grabsAnywhere(), because that flag also locks the gesture to the axis
        //  it starts on -
        //  and this picture has only one axis, so a drag that began horizontally
        //  would be locked to the empty one and do nothing at all.
        int grabAt (juce::Point<float> p) const override
        {
            if (grabs().empty() || ! editable())
                return -1;

            //  The grip first, before the rail: the corner's x can land on the
            //  centre line, and the rail owns that whole column - so without
            //  this order a press on the grip becomes a drive drag. This is the
            //  one place the rail does not get its full height (12px around the
            //  corner's x, 18px up from the picture's foot).
            if (grabs().size() > 1 && gripZone().contains (p))
                return 1;

            const auto& h = grabs()[0];
            if (p.y >= railTop_ - kRailInset && p.y <= railBottom_ + kRailInset
                && std::abs (p.x - h.at.x) <= kRailHalfWidth)
                return 0;

            return EngineView::grabAt (p);
        }

        //  Whether the engine is driving this parameter, and with what. Read
        //  straight off the engine rather than cached on a timer: the list is a
        //  handful of entries and a picture repaints far less often than the
        //  audio callback runs.
        //
        //  This exists because a handle with a modulation on it looked exactly
        //  like one without: the drawer used to answer that question with its
        //  collar, and once the drawer went away the answer had nowhere to be
        //  drawn. A parameter that is being moved by something the hand is not
        //  holding is a different control, and the picture has to say so.
        juce::Colour modulationColour (const std::string& name) const
        {
            for (const auto& link : proc_.modulationLinks())
                if (link.destination == name && ! link.bypassed)
                    return moddrag::colourForSource (link.source);

            return {};
        }

        //  A ring around the puck in the driving source's own colour, wide
        //  enough to clear drawHandle's own halo. Two connections to one
        //  destination share the ring - the engine allows it, and a second ring
        //  1px outside the first is a smudge rather than a second reading.
        void drawModRing (juce::Graphics& g, juce::Point<float> at, juce::Colour colour,
                          bool hot) const
        {
            if (colour.isTransparent())
                return;

            const float r = (hot ? 5.5f : 4.0f) + 4.5f;
            g.setColour (colour.withAlpha (hot ? 0.95f : 0.70f));
            g.drawEllipse (at.x - r, at.y - r, r * 2.0f, r * 2.0f, 1.5f);
        }

        bool moveGrab (int h, juce::Point<int> delta) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;

            if (h == 1)
                return moveCorner (delta);

            const std::string name = gatePrefix_ + "drive";
            const float range = fxview::rangeOf (name);
            const float span = juce::jmax (1.0f, railBottom_ - railTop_);
            if (range <= 0.0f)
                return false;

            //  One pixel of travel is one pixel of puck: the rail holds the whole
            //  range over its own height, so the step is range / span. This is
            //  the one place fxdrag::apply's "range over plot height" would be
            //  wrong - the rail is inset by kRailInset at both ends, and mapping
            //  against the plot instead would make the puck creep ahead of the
            //  hand by that fraction.
            if (! fxview::nudge (proc_, name, -(float) delta.y * range / span))
                return false;

            if (moddrag::traceEnabled())
            {
                moddrag::trace ("shapedrag  " + juce::String (gatePrefix_)
                                + "  dy " + juce::String (delta.y)
                                + "  rail " + juce::String ((int) span)
                                + "  range " + juce::String (range, 1)
                                + "  dB/px " + juce::String (range / span, 3)
                                + "  drive " + juce::String (engineRawValue (proc_, gatePrefix_ + "drive"), 2));
            }

            return true;
        }

        //  The wheel, for the last half decibel: a notch is 0.5 dB, so a hundred
        //  and twenty of them cross the range, and one pixel of the rail is
        //  0.62 dB (60dB over the 97px the rail is inset to in a 113px picture)
        //  - the wheel is the finer of the two and the one a hand reaches for
        //  when it wants 6.5 rather than 6.
        //
        //  On the grip it turns the resonance, and since the drag gave that axis
        //  up (see moveCorner) this is the only way to set Q on the picture at
        //  all: a notch is 2% of the dial, which is finer than the 30px of
        //  two-axis drag this replaces ever managed. The drawer's
        //  `filter_resonance` dial is the other entry point and is unchanged.
        bool wheelGrab (int h, int steps) override
        {
            if (h < 0 || h >= (int) grabs().size())
                return false;

            if (h == 1)
                return fxview::nudge (proc_, gatePrefix_ + "filter_resonance",
                                      0.02f * (float) steps);

            return fxview::nudge (proc_, gatePrefix_ + "drive", 0.5f * (float) steps);
        }

        //  A drag on the grip: sideways moves the corner, and **nothing else**
        //  (erra, 2026-11-18, "选择一").
        //
        //  It used to be two axes at once - the gesture every EQ has trained
        //  hands for - because the corner lived in its own 30px strip. Once the
        //  filter became a layer over the picture that y axis collided with the
        //  drive rail, which owns the vertical gesture on the whole centre
        //  column: one pixel down would have been both "less drive" and "less Q"
        //  depending on whether the hand was 6px left or right. The resonance
        //  therefore leaves the drag and stays where it already was reachable
        //  twice over: the wheel on this grip (`wheelGrab`, 2% a notch - which
        //  always was the finer of the two) and `filter_resonance` in the drawer.
        //
        //  x is drawn at 1:1 against the picture, not as a fraction of the
        //  parameter's range, because a log-frequency axis makes a
        //  fraction-of-range step gain 7% on a long drag (the F.FX corner was
        //  measured doing exactly that before it was fixed). The step goes out
        //  through hzForX and back through noteForHz, which is what makes the
        //  corner land where the hand is.
        bool moveCorner (juce::Point<int> delta)
        {
            if (delta.x == 0)
                return false;

            //  Read live, not from shown_: shown_ is what the last timer tick
            //  saw, and a drag delivers several of these between ticks. Building
            //  each step on a stale value makes the corner creep behind the hand,
            //  which is exactly the complaint this gesture has to not earn.
            const float cut0 = engineRawValue (proc_, gatePrefix_ + "filter_cutoff");

            const float hz = fxview::hzForNoteValue (cut0);
            const float fromX = fxview::xForHz (layer_, (double) hz);
            const double toHz = fxview::hzForX (layer_, fromX + (float) delta.x);
            const float toNote = fxview::noteForHz (toHz);

            const bool any = fxview::nudge (proc_, gatePrefix_ + "filter_cutoff", toNote - cut0);

            if (any && moddrag::traceEnabled())
                moddrag::trace ("cornerdrag  " + juce::String (gatePrefix_)
                                + "  dx " + juce::String (delta.x)
                                + "  dy " + juce::String (delta.y)
                                + "  view " + getLocalBounds().toString()
                                + "  plot " + plot_.toString()
                                + "  layer " + layer_.toString()
                                + "  cut " + juce::String (engineRawValue (proc_, gatePrefix_ + "filter_cutoff"), 2)
                                + "  reso " + juce::String (engineRawValue (proc_, gatePrefix_ + "filter_resonance"), 3));

            return any;
        }

        //  ---- the head row: the two of the seven that were never dials -------
        //
        //  This pedal's drawer used to hold six cells and no picture explained
        //  any of them. The split is by what a parameter *is*:
        //
        //  drive           a number a curve can show            -> the rail
        //  type            a list of six                        -> the head row
        //  filter_order    where the filter sits in the chain   -> the head row
        //  filter_cutoff   a frequency                          -> the grip (a drag)
        //  filter_resonance a peak height                       -> the wash (a wheel)
        //  filter_blend    which side of the corner survives    -> the wash
        //
        //  All five continuous ones also exist as dials (see distortionLayout) but
        //  the two above do not: the picture answers "what is happening", the dial
        //  answers "what is it set to", and the second question is the one a hand
        //  asks while it is wiring a sweep. Type and order get no dial because
        //  neither is a number - a dial cannot hold "which of six" or "before or
        //  after", and a knob captioned with a word is just a button that takes
        //  two clicks to do what a click would.
        //
        //  TYPE is a list. Drawing it as a knob means the picture has to say
        //  "Soft Clip" in words anyway, so the words may as well be the control:
        //  `< Soft Clip >` steps with the arrows, and the name opens the six.
        //
        //  FILTER ORDER is not an order. In the engine it is Serum's
        //  Dist_PrePost - 0 the filter is not in the chain at all, 1 it runs
        //  before the shaper, 2 after it - and calling it "order" in the drawer
        //  is a lie the grid has been telling. Drawn as the switch it actually
        //  is, OFF / PRE / POST, the three states read without a word.
        enum class Hot { none, typePrev, typeNext, typeMid, order0, order1, order2 };

        void resized() override
        {
            EngineView::resized();          // lays out plot_, calls rebuildGrabs

            //  The head row is taken *before* the curve is placed, by shrinking
            //  the plot the curve is drawn in - not by painting over its top.
            //  The second rebuildGrabs is what puts the rail's ends back where
            //  the curve actually is now; the one inside resized() ran on the
            //  full height.
            //
            //  Only the band's copy gets one: the card's copy is the 89px map on
            //  the pedal, where a 16px chip would be a third of the picture and
            //  none of it would be pressable. Same rule as the rail.
            header_ = {};
            layer_ = {};
            if (editable())
            {
                header_ = plot_.removeFromTop (kHeaderH);

                //  The filter, as a *layer* rather than as a second picture
                //  (erra, 2026-11-18). This deliberately overrules the note that
                //  used to stand here, so read both before restoring it.
                //
                //  The old note said the two quantities must never share a
                //  rectangle, because one picture with two vertical scales is
                //  how a wave gets read as a wave that has been EQ'd. It was
                //  right about the danger and wrong about the cure. As a 30px
                //  strip the filter was a *second box*: its own plate, its own
                //  border, 60dB squeezed into 2dB/px, a full-size handle taking
                //  40% of its height, and the corner permanently in the right
                //  29% of the width (measured: docs/G1_MEASURED.md 12). On the
                //  glass it read as a control bolted under the picture rather
                //  than as part of it - and it charged the transfer curve 33 of
                //  the band's 131.
                //
                //  What makes sharing honest is what the layer refuses to be: no
                //  response curve, no dB axis, no ticks, no numbers until the
                //  pointer is on it. At rest it is one thing - a wash over the
                //  part of the spectrum the filter takes away - and a wash is a
                //  statement about a region, not a measurement against the
                //  picture's own axes. The curve gets all 113px back, which is
                //  what kHeaderH's note already promised before the strip took
                //  them.
                //
                //  The cost, written down so it is not discovered later: the
                //  filter's x is frequency and the curve's x is input level, so
                //  the two never share an axis. The layer is drawn underneath
                //  everything and only ever says "this side is being cut"; where
                //  the corner *is* gets said by the ticks, and only on hover.
                layer_ = plot_.withTop (plot_.getBottom()
                                        - std::round (plot_.getHeight() * kLayerFraction));

                layoutHeader();
                rebuildGrabs();
            }
        }

        //  Presses in the head row are the row's, and nothing else's: without
        //  this a click on an arrow would fall through to the rail's own hit
        //  test and start a drive drag under the pointer.
        //
        //  The row is hit-tested over a box 3px taller than the one it draws.
        //  The first version used the drawn box exactly, and a press two pixels
        //  low - which is where a hand lands when the plate's edge is a hairline
        //  on a light skin - fell through to the plot, hit nothing, and read as
        //  "the row's targets are off". The extra 3px is taken out of the rail's
        //  own strip, which starts 8px inside the plot, so nothing else loses.
        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto p = e.position.toFloat();

            if (! e.mods.isPopupMenu() && headerHitBox().contains (p))
            {
                if (typePrev_.contains (p))      { stepType (-1); return; }
                if (typeNext_.contains (p))      { stepType (1);  return; }
                if (typeMid_.contains (p))       { chooseType();  return; }
                for (int i = 0; i < 3; ++i)
                    if (orderSegment (i).contains (p)) { setOrder (i); return; }
                return;                          // the row's own gap: swallow it
            }

            EngineView::mouseDown (e);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            EngineView::mouseMove (e);

            const auto hot = hotAt (e.position.toFloat());
            if (hot != hot_)
            {
                hot_ = hot;
                repaint (headerHitBox().toNearestInt());
            }

            //  The frequency ticks are the picture's only hover-only mark, so
            //  "is the pointer in the picture" has to be a fact the paint can
            //  read. Repainted whole rather than in a band: the ticks are three
            //  1px lines plus three words and the wash under them does not
            //  change, so a partial repaint would have to be the plot anyway.
            {
                const bool in = plot_.contains (e.position.toFloat());
                if (in != pointerIn_)
                {
                    pointerIn_ = in;
                    repaint();
                }
            }

            //  Three cursors, because the picture does three things: the head
            //  row is buttons, the grip is a sideways drag, the curve is a
            //  one-axis rail. A hand that moves from the rail to the grip and
            //  keeps the same up-down arrow has been told the wrong thing about
            //  what the drag will do - and now that the grip only moves sideways
            //  (erra, 2026-11-18: resonance is the wheel's and the drawer dial's)
            //  the honest cursor is the left-right one.
            if (hot_ != Hot::none)
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            else if (grabs().size() > 1 && gripZone().contains (e.position.toFloat()))
                setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            else
                setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        }

        void mouseExit (const juce::MouseEvent& e) override
        {
            EngineView::mouseExit (e);
            if (hot_ != Hot::none)
            {
                hot_ = Hot::none;
                repaint (header_.toNearestInt());
            }
            if (pointerIn_)
            {
                pointerIn_ = false;
                repaint();
            }
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        }

        void syncFromEngine() override
        {
            const Settings s = read();

            //  The rings are the picture's only statement about what is driving
            //  it, and a connection can be made or broken somewhere else - the
            //  matrix, another view, the host. This used to repaint only when a
            //  *parameter* moved, so a connection dropped on this pedal from the
            //  matrix left its ring on screen until something else happened to
            //  change. A signature is cheap here: the bank has at most a few
            //  dozen rows and this runs on the UI tick.
            {
                juce::String sig;
                for (const auto& link : proc_.modulationLinks())
                    sig << juce::String (link.destination) << '|' << juce::String (link.source)
                        << '|' << (link.bypassed ? 'b' : 'a') << ';';

                if (sig != modSig_)
                {
                    modSig_ = sig;
                    repaint();
                }
            }

            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("fxshape  " + juce::String (gatePrefix_)
                                + "  type " + juce::String (s.type)
                                + "  driveDb " + juce::String (s.driveDb, 2)
                                + "  on " + juce::String (s.on ? 1 : 0)
                                + "  cut " + juce::String (s.cutoffNote, 2)
                                + "  reso " + juce::String (s.reso, 3)
                                + "  blend " + juce::String (s.blend, 2)
                                + "  order " + juce::String (s.order)
                                + "  mods " + juce::String ((int) proc_.modulationLinks().size()));

            //  The drag, proved from inside, for the same reason the filter
            //  picture does it: mouse injection stopped reaching this machine's
            //  components in November, so "the rail moves the drive" has to be
            //  answerable without a hand. What is checked is the thing a
            //  screenshot cannot show - that 20px of travel moves the drive by
            //  the rail's own step and the puck by the same 20px.
            if (! selftest_ && std::getenv ("ERRA_FX_SELFTEST") != nullptr
                && editable() && ! grabs().empty())
            {
                selftest_ = true;

                const std::string name = gatePrefix_ + "drive";
                const float d0 = engineRawValue (proc_, name);
                const float y0 = grabs()[0].at.y;

                moveGrab (0, { 0, -20 });

                const float d1 = engineRawValue (proc_, name);
                const float y1 = yForDrive ((double) d1);
                const float span = juce::jmax (1.0f, railBottom_ - railTop_);

                moddrag::trace ("shape-selftest  drive " + juce::String (d0, 2)
                                + " -> " + juce::String (d1, 2)
                                + "  (20px x " + juce::String (fxview::rangeOf (name) / span, 3) + " dB/px)"
                                + "  y " + juce::String (y0, 1) + " -> " + juce::String (y1, 1)
                                + "  (moved " + juce::String (y1 - y0, 1) + " for dy -20)"
                                + "  rail " + juce::String ((int) span)
                                + "  plot " + juce::String (plot_.getWidth(), 0)
                                + "x" + juce::String (plot_.getHeight(), 0)
                                //  The strip, not the puck: three presses along
                                //  the rail at input-free heights must all name
                                //  handle 0, or the control is still a dot.
                                + "  hit-top " + juce::String (grabAt ({ plot_.getCentreX(), railTop_ + 2.0f }))
                                + "  hit-bottom " + juce::String (grabAt ({ plot_.getCentreX(), railBottom_ - 2.0f }))
                                + "  miss-x " + juce::String (grabAt ({ plot_.getRight() - 4.0f, plot_.getCentreY() })));
            }

            //  The grip's own proof, and it needs its own flag because the
            //  handle only exists while the filter is in the chain: the pedal
            //  ships with ORDER = OFF, so a run that started there has no corner
            //  to drag. Setting PRE from outside and letting the next tick find
            //  it is what makes this reachable without a hand.
            //
            //  Three things are checked, and only the first one is about the
            //  drag:
            //
            //    1. the grip lands under the pointer (60px of drag moves it 60px
            //       - log-frequency axes cost 7% when a drag is stepped in
            //       fractions of range, which is what the F.FX corner was
            //       measured doing);
            //    2. a *vertical* drag changes nothing at all, because the
            //       resonance left this gesture (erra, 2026-11-18);
            //    3. the wash moves by the same dx as the grip - the wash is the
            //       only thing on this picture that says where the corner is, so
            //       a wash that lags the parameter would be a picture that lies.
            if (! selftestCorner_ && std::getenv ("ERRA_FX_SELFTEST") != nullptr
                && editable() && grabs().size() > 1)
            {
                selftestCorner_ = true;

                //  The leading edge of the wash, i.e. the first column the
                //  filter takes kTintSpanDb off - the saturation point, far
                //  enough into the wash that a rounding step cannot move it.
                //  (It used to be hard-coded 12dB, which was half the old 24dB
                //  span; at the 12dB span it would be the plateau itself, so the
                //  expression would silently stop meaning what it says. Tied to
                //  the constant instead.)
                auto washEdge = [this] (juce::Rectangle<float> rr)
                {
                    const int w = (int) std::ceil (rr.getWidth());
                    for (int i = 0; i <= w; ++i)
                    {
                        const float x = rr.getX() + (float) i;
                        if (-respDb (fxview::hzForX (rr, x)) >= kTintSpanDb)
                            return x;
                    }
                    return -1.0f;
                };

                //  ★ Sync before measuring the "before" position. This block
                //  runs ahead of the sameAs check at the bottom of the function,
                //  so `grabs()` still holds the *previous* tick's corner - the
                //  first run of this selftest reported 220px of travel for a
                //  60px drag because the pedal had been at its default cutoff
                //  when the grab was built. The drag itself was right; the
                //  measurement was reading a stale start.
                shown_ = read();
                rebuildGrabs();

                const float c0 = engineRawValue (proc_, gatePrefix_ + "filter_cutoff");
                const float r0 = engineRawValue (proc_, gatePrefix_ + "filter_resonance");
                const float x0 = grabs()[1].at.x;
                const float y0 = grabs()[1].at.y;
                const float w0 = washEdge (plot_);

                moveGrab (1, { 60, 0 });
                moveGrab (1, { 0, -20 });

                //  Measured after a re-read and a rebuild rather than straight
                //  off the parameters: the first version computed the "after"
                //  position with xForCutoff(), which reads shown_ - the value
                //  before the drag - and reported a puck that had not moved at
                //  all. What has to be proved is that the puck landed where the
                //  parameter says, so the puck is asked where it is.
                shown_ = read();
                rebuildGrabs();
                const float c1 = shown_.cutoffNote;
                const float r1 = shown_.reso;
                const float x1 = grabs()[1].at.x;
                const float y1 = grabs()[1].at.y;
                const float w1 = washEdge (plot_);

                moddrag::trace ("corner-selftest  cut " + juce::String (c0, 2)
                                + " -> " + juce::String (c1, 2)
                                + "  x " + juce::String (x0, 1) + " -> " + juce::String (x1, 1)
                                + "  (moved " + juce::String (x1 - x0, 1) + " for dx 60)"
                                + "  reso " + juce::String (r0, 3)
                                + " -> " + juce::String (r1, 3)
                                + "  (moved " + juce::String (r1 - r0, 3) + " for dy -20)"
                                + "  y " + juce::String (y0, 1) + " -> " + juce::String (y1, 1)
                                + "  view " + getLocalBounds().toString()
                                + "  plot " + plot_.toString()
                                + "  layer " + layer_.toString()
                                + "  wash " + juce::String (w0, 1)
                                + " -> " + juce::String (w1, 1)
                                + "  (moved " + juce::String (w1 - w0, 1) + ")"
                                + "  peak " + juce::String (respDb (fxview::hzForNoteValue (c1)), 2)
                                + " dB  q " + juce::String (qForReso ((double) r1), 2)
                                + "  hit " + juce::String (grabAt (cornerPoint()))
                                + "  miss " + juce::String (grabAt ({ plot_.getX() + 6.0f,
                                                                      plot_.getCentreY() }))
                                //  Where a drag from the LFO panel would land.
                                //  Without destinationAt these three were all
                                //  empty and the pedal silently refused every
                                //  drop, which is invisible in a screenshot and
                                //  indistinguishable from "the engine does not
                                //  take modulation here".
                                + "  drop-rail " + juce::String (destinationAt (plot_.getCentre().toInt()))
                                + "  drop-grip " + juce::String (destinationAt (cornerPoint().toInt()))
                                + "  drop-out " + juce::String (destinationAt ({ 4, 4 })));
            }

            if (s.sameAs (shown_))
                return;
            shown_ = s;
            rebuildGrabs();
            repaint();
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (r.getWidth() < 8.0f || r.getHeight() < 8.0f)
                return;

            //  The head row is drawn first and lives above `r`: resized() took it
            //  out of plot_ before the curve was placed, so these two never
            //  share a pixel.
            drawHeader (g);

            //  The filter's wash goes down first, under everything: the axes,
            //  the rail and the curve are all drawn after it, so the curve stays
            //  crisp and its own colour instead of being tinted by the region it
            //  happens to cross.
            drawFilterLayer (g, r);

            // These axes are the wave, not the spectrum, so this picture does not
            // use fxview's frequency window: the input runs the full width from
            // -1 to +1 and the output the full height. The identity line down the
            // middle is what the shaper is read against.
            const float midY = r.getCentreY();
            const double scale = (double) r.getHeight() * 0.5 * 0.92;
            auto outY = [&] (double out) { return midY - (float) (out * scale); };

            g.setColour (osui::kBody.withAlpha (editable() ? 0.10f : 0.18f));
            g.drawVerticalLine ((int) r.getCentreX(), r.getY(), r.getBottom());
            g.setColour (osui::kBody.withAlpha (0.30f));
            g.drawHorizontalLine ((int) midY, r.getX(), r.getRight());

            //  The rail the handle rides, and only on the copy that can be
            //  dragged: the card's copy is a 89px map of the pedal, where a
            //  track and two ticks would be noise rather than an invitation. It
            //  is drawn here, under the curve, because the curve is what the
            //  rail is about - a track over the trace would read as a ruler laid
            //  on top of the picture.
            //
            //  A slot rather than a line: at 1px and 0.13 alpha the first
            //  attempt was invisible on this skin, so the control looked like a
            //  puck lying on the picture for no reason. 5px wide, filled, and
            //  outlined, it reads as the groove every other draggable thing on
            //  the page sits in. The two end ticks are the range: -30 at the
            //  bottom, +30 at the top. There is no tick at 0 dB because 0 dB is
            //  exactly the wave's own horizontal axis, which the picture already
            //  draws across its full width.
            if (editable() && railBottom_ > railTop_)
            {
                const float cx = plot_.getCentreX();
                const float w = 5.0f;

                g.setColour (osui::kBody.withAlpha (0.09f));
                g.fillRoundedRectangle (cx - w * 0.5f, railTop_, w,
                                        railBottom_ - railTop_, w * 0.5f);
                g.setColour (osui::kBody.withAlpha (0.30f));
                g.drawRoundedRectangle (cx - w * 0.5f, railTop_, w,
                                        railBottom_ - railTop_, w * 0.5f, 1.0f);

                g.setColour (osui::kBody.withAlpha (0.34f));
                g.drawLine (cx - 5.0f, railTop_ + 0.5f, cx + 5.0f, railTop_ + 0.5f, 1.0f);
                g.drawLine (cx - 5.0f, railBottom_ - 0.5f, cx + 5.0f, railBottom_ - 0.5f, 1.0f);
            }

            const int type = shown_.type;
            const double drive = driveFor (type, (double) shown_.driveDb);
            const int steps = juce::jmax (32, (int) r.getWidth());

            juce::Path p, identity;
            for (int i = 0; i <= steps; ++i)
            {
                const double t = (double) i / (double) steps;
                const double in = t * 2.0 - 1.0;
                const float x = r.getX() + (float) (t * (double) r.getWidth());

                // Clamped into the window: two of the six shapers can leave it at
                // extreme drive, and a curve drawn off the top of the picture is
                // a curve the reader cannot finish.
                const float y = outY (juce::jlimit (-1.0, 1.0, shape (type, in, drive)));

                if (i == 0)
                {
                    p.startNewSubPath (x, y);
                    identity.startNewSubPath (x, outY (in));
                }
                else
                {
                    p.lineTo (x, y);
                    identity.lineTo (x, outY (in));
                }
            }

            g.setColour (osui::kBody.withAlpha (0.22f));
            g.strokePath (identity, juce::PathStrokeType (1.0f));

            if (! shown_.on)
            {
                fxview::drawBypassed (g, r);
                g.setColour (accent_.base.withAlpha (0.75f));
                g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));

                //  No handle and no puck: `rebuildGrabs()` clears them while the
                //  pedal is off, and it owns that question for both draw sites.
                return;
            }

            // Filled back to the identity rather than to the floor: a transfer
            // curve is read as how far the wave has been bent away from the line
            // it went in on, so that is what the area between them means.
            juce::Path filled (p);
            for (int i = steps; i >= 0; --i)
            {
                const double t = (double) i / (double) steps;
                filled.lineTo (r.getX() + (float) (t * (double) r.getWidth()),
                               outY (t * 2.0 - 1.0));
            }
            filled.closeSubPath();

            g.setColour (accent_.base.withAlpha (neu::areaAlpha (0.14f)));
            g.fillPath (filled);
            g.setColour (accent_.base.withAlpha (0.28f));
            g.strokePath (p, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));

            // The number is deliberately NOT printed in this corner any more.
            // It used to be a plate at the picture's top-left, on the argument
            // that a curve should carry the drive it was drawn from. On the
            // glass it read as a second, boxed value under the TYPE chip - the
            // same reading the panel's DRIVE knob above already shows - and it
            // sat exactly where the curve starts for half the shapers.
            // The value a hand needs is the one that follows the puck
            // (drawRailHandle), and that one only appears while it is being
            // moved: see below.
            if (! grabs().empty())
                drawRailHandle (g, r);
        }

        //  The puck, and - only while the hand is on it - its number beside it.
        //  Nothing else on this picture prints the drive, so this is the only
        //  place the value appears while dragging; and it appears *here*, next
        //  to the puck, because on a 962px picture the corner is 480px away
        //  from the rail - too far to glance at mid-drag. The plate behind it
        //  is what keeps a 4-digit string legible over the trace.
        void drawRailHandle (juce::Graphics& g, juce::Rectangle<float> r)
        {
            const auto at = grabs()[0].at;
            const bool live = hovered() == 0 || grabbed() == 0;

            if (live)
            {
                const juce::String value (shown_.driveDb, 1);
                const juce::String text = value + " dB";
                g.setFont (osui::labelFont (10.0f));
                const float w = g.getCurrentFont().getStringWidthFloat (text) + 8.0f;

                auto chip = juce::Rectangle<float> (at.x + 12.0f, at.y - 7.0f, w, 14.0f)
                                .constrainedWithin (r);
                g.setColour (osui::kTextBg.withAlpha (0.86f));
                g.fillRoundedRectangle (chip, 3.0f);
                g.setColour (accent_.base.withAlpha (0.9f));
                g.drawText (text, chip, juce::Justification::centred, false);
            }

            fxview::drawHandle (g, at, accent_.base, hovered() == 0);
            drawModRing (g, at, modulationColour (gatePrefix_ + "drive"), hovered() == 0);
        }

    private:
        //  The rail's own geometry. kRailInset keeps the puck whole at both ends
        //  of the travel - a handle drawn on the plot's edge loses half of
        //  itself, and a control that looks cut off looks broken rather than
        //  extreme. kRailHalfWidth is the strip the hand can land in: 28px wide
        //  by the rail's full 97px, against the 12px circle the base class
        //  tests, which on a 964px picture is 1.5% of the width.
        static constexpr float kRailInset = 8.0f;
        static constexpr float kRailHalfWidth = 14.0f;

        //  The head row, off the top of the plot: 18 of the band's 131. The
        //  curve keeps the other 113, which is more than the F.FX picture has
        //  for its own curve - so nothing here is paid for by the thing the
        //  picture is about. 16 was the row's height while its chip was drawn at
        //  9px; at the title size the word was being cropped by its own plate.
        static constexpr float kHeaderH = 18.0f;
        static constexpr int kTypeCount = 6;

        //  The layer: not cut off the picture, measured down from its foot. The
        //  wash is full height - a filter takes frequencies out of the whole
        //  spectrum, not out of the bottom third - but everything *drawn* lives
        //  down here: the three ticks, their words, the corner's chip and the
        //  grip. 55% gives that 62px of a 113px picture, 20 more than the old
        //  strip had, and leaves 51px of curve above it. It is also the
        //  rectangle the frequency axis is read against (xForHz/hzForX), which
        //  is sound because its width is the picture's.
        static constexpr float kLayerFraction = 0.55f;

        //  The grip: a handle on the picture's foot, and the box a hand aims at.
        //  20 wide by 18 tall rather than square: the target is a point on a
        //  line, the drag is horizontal, and 20px is what survives the 0.75
        //  scaling as a 15px screen target. kGripLift keeps the 12px circle
        //  whole - centred on the edge it would lose its lower half.
        static constexpr float kGripHalfW = 10.0f;
        static constexpr float kGripH = 18.0f;
        static constexpr float kGripLift = 6.0f;

        //  DigitalSvf's own bounds (digital_svf.h:26-27). The Q range still
        //  matters here - it is what makes the corner's response, and therefore
        //  the hardness of the wash's edge, what it is.
        static constexpr double kQMin = 0.5, kQMax = 16.0;

        //  How deep the wash goes, over how many dB it ramps there, and how much
        //  of its strength is lightness rather than hue.
        //
        //  All three were re-measured on the installed build (2026-11-18, erra:
        //  "开了 filter 后那个范围不是很明显，深浅和明亮程度"), against the
        //  picture's own second accent area - the fill between the transfer
        //  curve and the identity line, which is drawn *after* the wash:
        //
        //      fill                        dE  6.2   dL*  -4.4
        //      wash, 15% over a 24dB span  dE  9.3   dL*  -6.3   1.5x the fill
        //
        //  So the region was the fill's own colour said 1.5x louder, and 37% of
        //  it - 89 of the 240 design px the low pass takes - was *weaker* than
        //  the fill. That is the whole of "范围不明显": not that it is too pale,
        //  but that the pale part is indistinguishable from the texture already
        //  there, and it covers a third of the region.
        //
        //  Three changes, and the last one matters as much as the first:
        //
        //    kTintMax 0.15 -> 0.22     dE 13.8, 2.2x the fill
        //    kTintSpanDb 24 -> 12      full depth one octave from the corner
        //                              instead of two, which takes the plateau
        //                              from 40% of the taken range to 66% and
        //                              the invisible tail from 37% to 10%
        //    kWashDarken 0 -> 0.15     dL* -10.7: the fill is a *bright* pink,
        //                              so differing from it means differing in
        //                              lightness, not only in saturation
        //
        //  The ramp is still driven by the response itself, so Q still sets how
        //  hard the edge is and LP/BP/HP still need no special cases. What
        //  changed is only where "as much as it takes" saturates - and this
        //  picture has no dB axis, so the depth was always read as "taken"
        //  rather than as a number.
        static constexpr float kTintMax = 0.22f;
        static constexpr double kTintSpanDb = 12.0;
        static constexpr float kWashDarken = 0.15f;     // Colour::darker(), 1.0 = black

        //  Twelve alpha steps rather than one rectangle per column: a wash that
        //  changes every pixel is ~960 fills a frame, which shows up as a
        //  stutter while the grip is being dragged. The count is tied to the
        //  depth, not picked: one step here is 1.83% alpha, ~2.5 levels of green,
        //  i.e. the same per-step contrast the old eight steps had at 15%. Raise
        //  kTintMax and this has to come up with it or the ladder starts to show
        //  as bands.
        static constexpr int kBandSteps = 12;

        //  One formula in one place: the wash paints with it and the acceptance
        //  probe in _ws/_g1_dist_layer.py measures the pixels it produced, so a
        //  change to the ladder has to show up in the shot rather than in a
        //  second copy of the arithmetic.
        static int tintBandFor (double db) noexcept
        {
            return juce::jlimit (0, kBandSteps,
                                 (int) std::ceil (-db / kTintSpanDb * (double) kBandSteps));
        }

        static double qForReso (double reso)
        {
            const double p = juce::jlimit (0.0, 1.0, reso);
            return kQMin + (kQMax - kQMin) * p * p * p;
        }

        bool filterInChain() const noexcept { return shown_.order != 0; }

        //  The filter this pedal actually runs, in dB.
        //
        //  DigitalSvf with setBasic(true) (distortion_module.cpp:76): one
        //  second-order section whose output is low, band and high summed with
        //  the amounts vital derives from the blend -
        //
        //      b = pass_blend - 1                     (-1 .. +1)
        //      low  = max(-b, 0)      band = sqrt(1 - b*b)      high = max(b, 0)
        //
        //  (digital_svf.cpp:293-298). Because low^2 + band^2 = 1 while the two
        //  meet, the sum at the corner is exactly unity in every blend position,
        //  and the section's corner gain is Q - so the peak is 20*log10(Q)
        //  whatever the blend is. That peak is what makes the wash's edge hard at
        //  high Q and soft at low Q: it is the only thing on the picture that
        //  carries the resonance at all.
        //
        //  The three sections are summed as complex responses, not as magnitudes:
        //  low pass and high pass are 180 degrees apart below/above the corner,
        //  and adding their magnitudes would draw a bump where the filter has a
        //  null. With s = jw and D = (1-w^2) + j(w/Q):
        //
        //      H_low = 1/D      H_band = jw/D      H_high = -w^2/D
        double respDb (double hz) const
        {
            const double fc = juce::jmax (8.0f, fxview::hzForNoteValue (shown_.cutoffNote));
            const double w = juce::jlimit (1.0e-4, 1.0e4, hz / fc);
            const double q = qForReso ((double) shown_.reso);

            const double b = juce::jlimit (-1.0, 1.0, (double) shown_.blend - 1.0);
            const double low  = juce::jmax (-b, 0.0);
            const double band = std::sqrt (juce::jmax (0.0, 1.0 - b * b));
            const double high = juce::jmax (b, 0.0);

            const double re = low - high * w * w;
            const double im = band * w;
            const double num = std::sqrt (re * re + im * im);
            const double den = std::sqrt ((1.0 - w * w) * (1.0 - w * w) + (w / q) * (w / q));

            return 20.0 * std::log10 (juce::jmax (1.0e-6, num / juce::jmax (1.0e-6, den)));
        }

        float xForCutoff() const
        {
            return fxview::xForHz (layer_, fxview::hzForNoteValue (shown_.cutoffNote));
        }

        //  The grip: the corner's frequency, standing on the picture's foot.
        //
        //  It used to sit at the peak - +24.08dB at full resonance, 0.96px from
        //  the old strip's ceiling, which is why the old version had to clamp it
        //  6px clear and why the dot stopped sitting on the line it names at
        //  exactly the setting a hand reaches for. On the foot there is nothing
        //  to clamp: the vertical axis up there belongs to the drive rail, and a
        //  corner is a position on the spectrum, not a level.
        juce::Point<float> cornerPoint() const
        {
            return { xForCutoff(), plot_.getBottom() - kGripLift };
        }

        juce::Rectangle<float> gripZone() const
        {
            const float cx = xForCutoff();
            return { cx - kGripHalfW, plot_.getBottom() - kGripH,
                     kGripHalfW * 2.0f, kGripH };
        }

        void layoutHeader()
        {
            auto row = header_;

            const float chipW = juce::jmin (142.0f, row.getWidth() * 0.46f);

            //  A copy for the plate: removeFromLeft / removeFromRight shrink the
            //  rect they are called on, so carving the three zones out of the
            //  chip itself would leave the plate drawn only over the name - the
            //  two arrows would sit outside their own box.
            typeBox_  = row.removeFromLeft (chipW);
            auto inner = typeBox_;

            //  18px arrows, not 14. The glyph is six pixels of a fourteen-pixel
            //  zone, and the whole interface is drawn at 0.75 - so the target a
            //  hand aims at was ten screen pixels wide. The middle zone is the
            //  whole rest of the chip rather than the name's own text width:
            //  "click the name to see all six" is a promise the plate makes, and
            //  honouring it only where the letters are is how a control gets a
            //  reputation for being off.
            typePrev_ = inner.removeFromLeft (18.0f);
            typeNext_ = inner.removeFromRight (18.0f);
            typeMid_  = inner;
            typeName_ = inner;

            //  4px off the right: the last state of the order switch is flush
            //  against the picture's border otherwise, which reads as clipped.
            orderBox_ = row.removeFromRight (juce::jmin (120.0f, row.getWidth()))
                           .withTrimmedRight (4.0f);

            //  The zones, so "is the arrow where the click has to land" can be
            //  answered without a screenshot: this machine's mouse injection has
            //  been dead since November, and a head row whose rects are only
            //  visible in paint is a control nobody can test.
            if (moddrag::traceEnabled())
                moddrag::trace ("fxhead  row " + header_.toString()
                                + "  hit " + headerHitBox().toString()
                                + "  type " + typeBox_.toString()
                                + "  prev " + typePrev_.toString()
                                + "  next " + typeNext_.toString()
                                + "  mid " + typeMid_.toString()
                                + "  order " + orderBox_.toString());
        }

        //  What the row answers to, which is the row plus 3px of the plot's top
        //  edge. The rail's own strip starts 8px into the plot, so the two do
        //  not overlap; the 3px is a hand landing slightly low, not a second
        //  control.
        juce::Rectangle<float> headerHitBox() const
        {
            return header_.expanded (1.0f, 3.0f);
        }

        juce::Rectangle<float> orderSegment (int i) const
        {
            const float w = orderBox_.getWidth() / 3.0f;
            return { orderBox_.getX() + w * (float) i, orderBox_.getY(), w, orderBox_.getHeight() };
        }

        Hot hotAt (juce::Point<float> p) const
        {
            if (! headerHitBox().contains (p))
                return Hot::none;
            if (typePrev_.contains (p))  return Hot::typePrev;
            if (typeNext_.contains (p))  return Hot::typeNext;
            if (typeMid_.contains (p))   return Hot::typeMid;

            for (int i = 0; i < 3; ++i)
                if (orderSegment (i).contains (p))
                    return i == 0 ? Hot::order0 : (i == 1 ? Hot::order1 : Hot::order2);

            return Hot::none;
        }

        int typeIndex() const
        {
            return juce::jlimit (0, kTypeCount - 1,
                                 juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "type")));
        }

        int orderIndex() const
        {
            return juce::jlimit (0, 2,
                                 juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "filter_order")));
        }

        void setType (int next)
        {
            next = ((next % kTypeCount) + kTypeCount) % kTypeCount;
            proc_.setControlValue (gatePrefix_ + "type", (vital::mono_float) next);

            if (moddrag::traceEnabled())
                moddrag::trace ("fxhead  type -> " + juce::String (next));

            syncFromEngine();
            repaint();
        }

        void stepType (int direction) { setType (typeIndex() + direction); }

        void chooseType()
        {
            juce::PopupMenu menu;
            for (int i = 0; i < kTypeCount; ++i)
                menu.addItem (i + 1, typeName (i), true, i == typeIndex());

            //  Anchored at the chip's own bottom-left, not at the view. A menu
            //  set on the component as its target is positioned against the
            //  component's *whole* rectangle, so on this picture it opened under
            //  the waveform - 115px below the thing that was clicked, which
            //  reads as "the menu came out of the wrong place" and is exactly
            //  what ui/Menu.h's showBarMenu note warns about.
            osui::menu::showAt (menu, *this,
                                localPointToGlobal (typeBox_.getBottomLeft().toInt()),
                                [safe = juce::Component::SafePointer<FxDistortionView> (this)] (int result)
                                {
                                    if (safe != nullptr && result > 0)
                                        safe->setType (result - 1);
                                });
        }

        //  Three states, each one click away. A cycle is shorter to write and
        //  worse to use: to get from POST back to OFF is two clicks on a control
        //  that shows no hint of being a cycle - and the first version had a
        //  box that slid along a chain, which showed the routing beautifully and
        //  never said what it was for. Words, in a shape that is obviously a
        //  switch.
        void setOrder (int index)
        {
            index = juce::jlimit (0, 2, index);
            if (index == orderIndex())
                return;

            proc_.setControlValue (gatePrefix_ + "filter_order", (vital::mono_float) index);

            if (moddrag::traceEnabled())
                moddrag::trace ("fxhead  order -> " + juce::String (index));

            syncFromEngine();
            repaint();
        }

        void drawHeader (juce::Graphics& g)
        {
            if (header_.getWidth() < 60.0f)
                return;

            const bool hotPrev = hot_ == Hot::typePrev;
            const bool hotNext = hot_ == Hot::typeNext;
            const bool hotMid  = hot_ == Hot::typeMid;

            //  The type chip: a plate, two steppers, the name, and a caret. The
            //  caret is the only thing that says the name opens a list of six -
            //  the arrows alone would promise four more presses, which is also
            //  how you get there, but not how you see the sixth.
            //
            //  ★ Drawn in the pedal's accent rather than in neutral ink: see
            //  fxview::drawChipPlate. In `kBody` at 7%/24% this chip measured
            //  3-5 levels off its own background on the light skin, and the word
            //  was `kOffText` - the disabled label's colour - at 10px, which
            //  labelFont rounds *down* to 9. It read as a caption on the curve.
            fxview::drawChipPlate (g, typeBox_, accent_.base, true, hotMid);

            g.setFont (osui::labelFont (fxview::kChipFont));
            g.setColour (accent_.base.withAlpha (hotPrev ? 1.0f : 0.66f));
            g.drawText ("<", typePrev_, juce::Justification::centred, false);
            g.setColour (accent_.base.withAlpha (hotNext ? 1.0f : 0.66f));
            g.drawText (">", typeNext_, juce::Justification::centred, false);

            g.setColour (osui::kBodyText);
            const juce::String name = typeName (typeIndex());
            g.drawText (name, typeName_.reduced (3.0f, 0.0f), juce::Justification::centred, false);

            //  The caret follows the name rather than sitting at the zone's
            //  right edge: at the edge it lands beside the ">" stepper, and two
            //  right-pointing glyphs in a row read as one malformed button.
            //  After the text it belongs to the word, which is the thing that
            //  opens the list.
            const float textW = g.getCurrentFont().getStringWidthFloat (name);
            fxview::drawChipCaret (g, typeName_.getCentreX() + textW * 0.5f + 4.0f,
                                   typeMid_.getCentreY() + 1.0f, accent_.base, hotMid);

            drawOrderSwitch (g);

            //  A hairline under the row: without it the controls float in the
            //  picture's own space and read as annotations on the curve.
            g.setColour (osui::kBody.withAlpha (0.10f));
            g.drawHorizontalLine ((int) header_.getBottom(), header_.getX(), header_.getRight());
        }

        //  OFF | PRE | POST, with the live one lit. The chain drawing this
        //  replaced said where the filter sits and nothing else: no word for the
        //  state, no sign it could be pressed, and a cycle that took two clicks
        //  to come back. A switch says what it is, and every state is one click.
        void drawOrderSwitch (juce::Graphics& g)
        {
            if (orderBox_.getWidth() < 60.0f)
                return;

            g.setColour (accent_.base.withAlpha (0.08f));
            g.fillRoundedRectangle (orderBox_, 3.0f);
            g.setColour (accent_.base.withAlpha (0.34f));
            g.drawRoundedRectangle (orderBox_.reduced (0.5f), 2.5f, 1.0f);

            static const char* const kNames[] = { "OFF", "PRE", "POST" };
            const int order = orderIndex();
            g.setFont (osui::labelFont (10.0f));

            for (int i = 0; i < 3; ++i)
            {
                const auto seg = orderSegment (i);
                const bool on = i == order;
                const bool hot = hot_ == (i == 0 ? Hot::order0 : (i == 1 ? Hot::order1 : Hot::order2));

                if (i > 0)
                {
                    g.setColour (accent_.base.withAlpha (0.20f));
                    g.drawVerticalLine ((int) seg.getX(), seg.getY() + 2.0f, seg.getBottom() - 2.0f);
                }

                if (on || hot)
                {
                    g.setColour (accent_.base.withAlpha (on ? 0.26f : 0.12f));
                    g.fillRoundedRectangle (seg.reduced (1.0f, 1.0f), 2.5f);
                }

                g.setColour (on ? accent_.base
                                : osui::kBodyText.withAlpha (hot ? 1.0f : 0.62f));
                g.drawText (kNames[i], seg, juce::Justification::centred, false);
            }
        }

        //  The filter, as a wash inside the curve's own picture (erra,
        //  2026-11-18). It used to be a second box under this one.
        //
        //  What it draws, in order: a wash over the part of the spectrum the
        //  filter takes away, then - only while the pointer is in the picture -
        //  a three-tick frequency scale and, on the grip, the corner's own
        //  reading. What it does *not* draw is a response curve, a 0dB line, a
        //  dB axis or a border: every one of those is what made the old strip
        //  read as a second chart with a second vertical scale underneath the
        //  first, which is the thing `resized()` has the long note about.
        //
        //  The wash is driven by the response itself rather than by a hand-drawn
        //  feather, and that one decision does four jobs:
        //
        //    alpha(x) = kTintMax * clamp(-respDb(hz(x)) / kTintSpanDb, 0, 1)
        //
        //  1. low pass / band pass / high pass all come out right with no special
        //     cases - LP washes the right, HP the left, BP both sides and leaves
        //     a clear slot around the corner;
        //  2. the resonance needs no separate mark: Q steepens the response, and
        //     a steeper response is a harder edge on the wash, so the same tint
        //     reads sharp at Q 16 and soft at Q 0.5;
        //  3. the depth of the wash says how much is being taken (it saturates at
        //     kTintSpanDb, so the far end of a low pass is uniform rather than
        //     arbitrarily dark);
        //  4. there is no constant to tune and no shape that can disagree with
        //     what the engine is actually doing.
        //
        //  Nothing is drawn when the filter is out of the chain: a wash at 0%
        //  everywhere would be the old strip's dashed "inert" line by another
        //  name, and the head row already says OFF in words.
        void drawFilterLayer (juce::Graphics& g, juce::Rectangle<float> r)
        {
            if (! editable() || ! shown_.on || ! filterInChain())
                return;
            if (layer_.getWidth() < 40.0f || r.getWidth() < 40.0f)
                return;

            //  The band steps live on the class so the selftest can measure the
            //  same ladder the painter uses; see tintBandFor.
            const int w = (int) std::ceil (r.getWidth());

            int runStart = 0, runBand = -1;
            auto flush = [&] (int endX)
            {
                if (runBand > 0 && endX > runStart)
                {
                    //  Darkened, not just tinted: see kWashDarken. The transfer
                    //  curve's own fill is a bright pale accent, so a bright
                    //  wash - however strong - keeps reading as part of the
                    //  fill; the separation has to come from lightness.
                    g.setColour (accent_.base.darker (kWashDarken)
                                     .withAlpha (kTintMax * (float) runBand
                                                 / (float) kBandSteps));
                    g.fillRect ((float) (r.getX() + (float) runStart), r.getY(),
                                (float) (endX - runStart), r.getHeight());
                }
            };

            for (int i = 0; i <= w; ++i)
            {
                const float x = r.getX() + (float) i;
                const int band = tintBandFor (respDb (fxview::hzForX (r, x)));

                if (band != runBand)
                {
                    flush (i);
                    runBand = band;
                    runStart = i;
                }
            }
            flush (w + 1);

            if (! grabs().empty() && grabs().size() > 1)
            {
                const auto at = grabs()[1].at;
                const bool live = hovered() == 1 || grabbed() == 1;

                //  The scale, and only while the pointer is in the picture: at
                //  rest a frequency axis floating over a transfer curve is
                //  exactly the second reading this whole change is removing.
                //  100 / 1k / 10k are the three every hand already knows, and
                //  they are enough to place the corner by eye - the number
                //  itself is on the grip's chip, where it is exact.
                if (pointerIn_ || grabbed() == 1)
                {
                    g.setFont (osui::labelFont (10.0f));

                    static const double kTicks[] = { 100.0, 1000.0, 10000.0 };
                    static const char* const kTickNames[] = { "100", "1k", "10k" };

                    for (int i = 0; i < 3; ++i)
                    {
                        const float x = fxview::xForHz (r, kTicks[i]);
                        if (x < r.getX() + 2.0f || x > r.getRight() - 2.0f)
                            continue;

                        g.setColour (osui::kBody.withAlpha (0.34f));
                        g.drawLine (x, r.getBottom() - 5.0f, x, r.getBottom(), 1.0f);

                        //  The word sits to the right of its tick and above the
                        //  grip's own band, so the two never fight for the same
                        //  pixels.
                        g.setColour (osui::kBodyText.withAlpha (0.52f));
                        g.drawText (kTickNames[i],
                                    juce::Rectangle<float> (x + 3.0f, r.getBottom() - 18.0f,
                                                            30.0f, 12.0f),
                                    juce::Justification::centredLeft, false);
                    }
                }

                //  The corner's own reading, on the grip: the one number the
                //  ticks cannot give exactly. Narrower than the old strip's chip
                //  because there is no second axis to name - Q is a parameter
                //  here, not a height.
                if (live)
                {
                    const juce::String text = fxview::hzText (fxview::hzForNoteValue (shown_.cutoffNote))
                                            + "   Q " + juce::String (qForReso (shown_.reso), 1);

                    g.setFont (osui::labelFont (10.0f));
                    const float cw = g.getCurrentFont().getStringWidthFloat (text) + 10.0f;
                    auto chip = juce::Rectangle<float> (at.x + 10.0f, at.y - 22.0f, cw, 14.0f)
                                    .constrainedWithin (r.reduced (1.0f));

                    g.setColour (osui::kTextBg.withAlpha (0.88f));
                    g.fillRoundedRectangle (chip, 3.0f);
                    g.setColour (accent_.base.withAlpha (0.9f));
                    g.drawText (text, chip, juce::Justification::centred, false);
                }

                //  The grip is a handle like the rail's - same call, same size -
                //  because it is the same kind of thing: a point the hand holds.
                //  It stands on the picture's foot rather than at the peak, so a
                //  resonance of Q 16 has nothing to push out of the frame.
                fxview::drawHandle (g, at, accent_.base, hovered() == 1);

                //  One ring for the two parameters this grip stands for. The
                //  corner is the one it is named after, so a connection there
                //  wins the colour; a resonance-only connection borrows the ring
                //  rather than going unmarked, because "something else is moving
                //  this" is the fact worth seeing at a glance.
                juce::Colour mod = modulationColour (gatePrefix_ + "filter_cutoff");
                if (mod.isTransparent())
                    mod = modulationColour (gatePrefix_ + "filter_resonance");

                drawModRing (g, at, mod, hovered() == 1);
            }
        }

        //  Drive -> a place on the rail. Read from the parameter's own range
        //  rather than from the -30/+30 this shaper happens to use, so a table
        //  change moves the rail with it instead of leaving the puck hanging at
        //  one end for the whole top decade.
        float yForDrive (double db) const
        {
            float lo = -30.0f, hi = 30.0f;
            if (const auto* d = detailsFor (gatePrefix_ + "drive"))
            {
                lo = d->min;
                hi = d->max;
            }

            const float span = juce::jmax (1.0e-3f, hi - lo);
            const float t = juce::jlimit (0.0f, 1.0f, ((float) db - lo) / span);
            return railBottom_ - t * (railBottom_ - railTop_);
        }

        struct Settings
        {
            float driveDb = 0.0f;
            int type = 0;
            bool on = true;

            //  The filter half of the pedal, which the wash draws. Read on
            //  every sync even when the wash is not drawn (the card's copy and a
            //  pedal that is off both skip it), because `sameAs` below is what
            //  decides whether the picture has to be redrawn at all.
            float cutoffNote = 80.0f;       // midi note, 8..136 (SerumTables.h:1367)
            float reso = 0.5f;              // 0..1 (1369)
            float blend = 0.0f;             // 0..2, and 0 is pure low pass (1366)
            int order = 0;                  // 0 off / 1 pre / 2 post (1368)

            bool sameAs (const Settings& o) const
            {
                return std::abs (driveDb - o.driveDb) < 1.0e-3f && type == o.type && on == o.on
                    && std::abs (cutoffNote - o.cutoffNote) < 1.0e-2f
                    && std::abs (reso - o.reso) < 1.0e-3f
                    && std::abs (blend - o.blend) < 1.0e-3f
                    && order == o.order;
            }
        };

        Settings read() const
        {
            Settings s;
            s.driveDb     = fxview::liveValue (proc_, gatePrefix_, gatePrefix_ + "drive");
            s.type        = juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "type"));
            s.on          = fxview::running (proc_, gatePrefix_);
            s.cutoffNote  = engineRawValue (proc_, gatePrefix_ + "filter_cutoff");
            s.reso        = engineRawValue (proc_, gatePrefix_ + "filter_resonance");
            s.blend       = engineRawValue (proc_, gatePrefix_ + "filter_blend");
            s.order       = juce::roundToInt (engineRawValue (proc_, gatePrefix_ + "filter_order"));
            return s;
        }

        static juce::String typeName (int type)
        {
            static const char* const names[] = { "Soft Clip", "Hard Clip", "Linear Fold",
                                                 "Sine Fold", "Bit Crush", "Down Sample" };
            if (type >= 0 && type < (int) (sizeof (names) / sizeof (names[0])))
                return names[type];
            return "Distortion";
        }

        // vital's utils::mod (poly_utils.h:541): the positive fractional part,
        // which is what makes the two fold shapes repeat the way they do.
        static double mod1 (double v) { return v - std::floor (v); }

        // vital::Distortion::getDriveValue (distortion.h:76-85) - the knob's dB
        // turned into whatever the shaper below measures its drive in.
        static double driveFor (int type, double db)
        {
            const double kMinDrive = -30.0, kMaxDrive = 30.0;
            const double kPeriodScale = 1.0 / 88200.0;
            const double kMinMult = 32.0 / 2147483647.0;
            const double clamped = juce::jlimit (kMinDrive, kMaxDrive, db);
            const double travel = juce::jmax (0.0, clamped - kMinDrive) / (kMaxDrive - kMinDrive);

            if (type == 4)                       // bit crush: travel squared, as a step size
                return juce::jlimit (kMinMult, 1.0, travel * travel);

            if (type == 5)                       // downsample: the same travel inverted
            {
                const double inv = 1.0 / juce::jlimit (kMinMult, 1.0, (1.0 - travel) * (1.0 - travel));
                return juce::jmax (inv * 0.99, 1.0) * kPeriodScale;
            }

            return std::pow (10.0, clamped / 20.0);      // the other four: plain dB
        }

        // vital::Distortion::getDrivenValue (distortion.cpp:78-93), in its own
        // order. `drive` is what driveFor above returned, which is why the last
        // two divide by it rather than multiply.
        static double shape (int type, double value, double drive)
        {
            switch (type)
            {
                case 0:  return std::tanh (value * drive);
                case 1:  return juce::jlimit (-1.0, 1.0, value * drive);
                case 2:
                {
                    const double range = mod1 (value * drive * 0.25 + 0.75);
                    return std::abs (range * -4.0 + 2.0) - 1.0;
                }
                case 3:
                    return std::sin (juce::MathConstants<double>::twoPi
                                     * mod1 (value * drive * -0.25 + 0.5));
                case 4:
                    return std::floor (value / drive + 0.5) * drive;
                case 5:
                {
                    const double period = 1.001 - 1.0 / 88200.0 / drive;
                    return std::floor (value / period + 0.5) * period;
                }
                default: return value;
            }
        }

        std::string gatePrefix_;
        juce::Rectangle<float> header_, typeBox_, typePrev_, typeNext_, typeMid_, typeName_, orderBox_;
        juce::Rectangle<float> layer_;      //  the filter's band inside the picture, not a pane
        Hot hot_ = Hot::none;
        bool pointerIn_ = false;            //  the ticks only exist while the pointer is
        float railTop_ = 0.0f;
        float railBottom_ = 0.0f;
        bool selftest_ = false;
        bool selftestCorner_ = false;
        juce::String modSig_;
        Settings shown_;
    };

    // ---- ANALYSIS: the output, as it is happening ---------------------------
    //
    //  Vital's ADVANCED page ends in a two-pane ANALYSIS box: an oscilloscope
    //  over a spectrogram, both fed from the engine's own audio history. The
    //  fork never built it, and the reason was not the data: SynthBase has been
    //  filling oscilloscope_memory_ and audio_memory_ on every block since the
    //  fork began, and the wrapper's getOscilloscopeMemory()/getAudioMemory()
    //  are right there on the engine. What was missing was a consumer - the
    //  official-UI path passes them to FullInterface, and the fork's own editor
    //  is a different class that never asked for them.
    //
    //  So this is not new engine capability, it is the last mile of one that was
    //  already running. Two views rather than one because they answer different
    //  questions: the scope shows the waveform the patch is making right now,
    //  the spectrogram shows which frequencies it is spending its energy on.
    //
    //  Neither writes to the engine. They are read-only pictures of the output,
    //  which is also why they are the one pair of views that takes no parameter.
    //
    //  Silence is drawn as nothing.
    //
    //  Three attempts, in order: a grid with a flat accent line (reads as a
    //  rendering fault - docs/UI_DE_AI_PLAN.md 5), then the words "NO SIGNAL"
    //  (reads as a dialog about the pane rather than a pane), and now an empty
    //  glass rectangle. A meter with no level is a meter with no level: the lit
    //  part is the message, and its absence is the whole message. Anything drawn
    //  in the middle of an empty pane on a desktop competes with the wallpaper
    //  behind it and with the character above it, and a caption loses that
    //  contest.
    //
    //  So the branch below is `return;` and there is no helper to call. If a
    //  future view needs its idle state spelled out, it needs a *reason* - the
    //  two here sit on a desktop that is already the answer.
    //
    //  Both of these stopped being shown by anything when the mascot window
    //  swapped them for the level meter at the bottom of this block. They are
    //  kept rather than deleted: they are the only pictures of the output this
    //  UI has, they cost nothing when nobody instantiates them, and the reason
    //  they went off the desktop is geometry (see LevelMeterView), not that the
    //  scope stopped being true.

    class AnalysisScopeView : public EngineView
    {
    public:
        AnalysisScopeView (ErraSynthAudioProcessor& proc, Accent accent)
            : EngineView (proc, accent)
        {
            setCaption ("OUTPUT");
        }

        // Pointers, not copies: the engine owns both buffers and rewrites them
        // every block. Copying 512 poly_floats at 30Hz would be pure waste.
        void setMemory (const vital::poly_float* memory) { memory_ = memory; }

        // The scope reads the engine's buffer at paint time, so a poll has
        // nothing to copy - all it has to do is ask for the repaint.
        void syncFromEngine() override { repaint(); }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> area) override
        {
            //  The engine already triggers this for us. updateMemoryOutput resets
            //  its write head once it has held a whole number of note periods, so
            //  [0, 512) is one steady, period-aligned window of the output that
            //  does not move between polls. Which is why the trigger search this
            //  used to do is gone: hunting a second time for the first upward
            //  zero crossing started the window wherever that crossing happened
            //  to be that frame, cutting the window down by a different amount
            //  every 33ms. On a steady note that read as the waveform breathing
            //  sideways, and it was most of what made this look wrong.
            constexpr int kPoints = vital::kOscilloscopeMemoryResolution;

            bool silent = memory_ == nullptr;
            for (int i = 0; ! silent && i < kPoints; ++i)
                silent = std::abs (memory_[i][0]) < 1.0e-5f
                      && std::abs (memory_[i][1]) < 1.0e-5f;

            //  Nothing at all: no wave, no zero line, no word. See the note above
            //  drawNoSignal's old place - a pane with nothing playing is a pane
            //  with nothing in it.
            if (silent)
                return;

            if (area.getWidth() < 4.0f)
                return;

            const float midY  = area.getCentreY();
            const float halfH = area.getHeight() * 0.46f;

            //  One rule, at zero. Three rules across a 30px plot spent more ink on
            //  the grid than on the waveform and left the waveform to be picked
            //  out from between them (docs/UI_DE_AI_PLAN.md 5).
            g.setColour (osui::kBorder.withAlpha (0.16f));
            g.drawHorizontalLine (juce::roundToInt (midY), area.getX(), area.getRight());

            const int   width = juce::jmax (1, juce::roundToInt (area.getWidth()));
            const float step  = (float) kPoints / (float) width;

            //  Every pixel owns the slice of samples underneath it and draws the
            //  whole slice, not one survivor of it. One sample per pixel threw
            //  ~3/4 of the buffer away, and where the trace moved faster than the
            //  pixel grid the survivor landed on a different part of the slope
            //  each frame - the stair steps in the old picture. Slices also turn
            //  a waveform too fast to resolve into a band instead of an alias,
            //  which is the honest thing for it to do.
            //
            //  One channel, not two: at this size the right channel lands within
            //  a pixel or two of the left, so the pair reads as a doubled, dirty
            //  line rather than as stereo. Left is the one never cancelled by
            //  anything downstream of it.
            auto sliceFirst = [step] (int x) { return (int) ((float) x * step); };
            auto sliceLast  = [step] (int x)
            {
                const int first = (int) ((float) x * step);
                return juce::jmin (vital::kOscilloscopeMemoryResolution,
                                   juce::jmax (first + 1, (int) ((float) (x + 1) * step)));
            };

            auto sampleAt = [this] (int i)
            {
                //  A gentle display gain, not a level meter. Measured on this
                //  window, a note at velocity 0.8 peaks around 0.47 of full
                //  scale and the trace then used 45% of a 30px box - a thin wire
                //  in a lot of empty panel. tanh rather than a straight
                //  multiply because it never flattens a peak: 0.47 draws at
                //  0.74, 0.7 at 0.89, and full scale at 0.96, all with the shape
                //  still its own.
                return std::tanh (juce::jlimit (-1.0f, 1.0f, memory_[i][0]) * 2.0f);
            };

            juce::Path trace;

            for (int x = 0; x < width; ++x)
            {
                float hi = -2.0f;
                for (int i = sliceFirst (x); i < sliceLast (x); ++i)
                    hi = juce::jmax (hi, sampleAt (i));

                const float px = area.getX() + (float) x + 0.5f;
                const float py = midY - hi * halfH;

                if (x == 0) trace.startNewSubPath (px, py);
                else        trace.lineTo (px, py);
            }

            for (int x = width - 1; x >= 0; --x)
            {
                float lo = 2.0f;
                for (int i = sliceFirst (x); i < sliceLast (x); ++i)
                    lo = juce::jmin (lo, sampleAt (i));

                trace.lineTo (area.getX() + (float) x + 0.5f, midY - lo * halfH);
            }

            trace.closeSubPath();

            //  Fill plus outline, because the two carry different halves of the
            //  drawing. A slow waveform has slices a fraction of a pixel tall, so
            //  the fill alone is invisible - the outline is what draws its curve.
            //  A fast one has slices the full height, so the outline alone would
            //  be a hairline box - the fill is what gives it body.
            //
            //  The weight follows the panel rather than being a constant. This
            //  plot is 18px tall at the smallest mascot size and 72px at the
            //  largest, and a fixed 1.4 is chunky on the first and a hair on the
            //  second - measured at both ends, which is the only way this number
            //  was ever going to be right for the size the user actually runs.
            const float weight = juce::jlimit (1.0f, 2.2f, area.getHeight() / 22.0f);

            g.setColour (accent_.base.withAlpha (0.30f));
            g.fillPath (trace);
            g.setColour (accent_.base.withAlpha (0.95f));
            g.strokePath (trace, juce::PathStrokeType (weight));
        }

    private:
        const vital::poly_float* memory_ = nullptr;
    };

    // The spectrogram. Vital renders one with an OpenGL line renderer and a
    // 14-bit FFT; a 120px card in an overlay does not have the pixels to make
    // that worth the dependency, so this is a plain magnitude bar graph on a
    // log frequency axis - the same axis the wavetable SP view uses, so the two
    // read consistently.
    class AnalysisSpectrumView : public EngineView
    {
    public:
        AnalysisSpectrumView (ErraSynthAudioProcessor& proc, Accent accent)
            : EngineView (proc, accent)
        {
            setCaption ("SPECTRUM");
            bands_.assign ((size_t) kPoints, 0.0f);
            smoothed_.assign ((size_t) kPoints, 0.0f);
        }

        void setMemory (const vital::StereoMemory* memory) { memory_ = memory; }

        // Driven from the editor's timer rather than from syncFromEngine: the
        // FFT is the expensive half and it must not run while the overlay is
        // closed. A plain poll has no samples to copy, so it is a no-op.
        void syncFromEngine() override {}

        // The engine hands out its history as a ring buffer; this pulls the last
        // kFftSize samples out of it in order and transforms them.
        void update()
        {
            if (memory_ == nullptr || ! isShowing())
                return;

            constexpr int kFftSize = 512;
            constexpr int kBins = kFftSize / 2;

            if ((int) fft_.size() < 2 * kFftSize)
                fft_.assign ((size_t) (2 * kFftSize), 0.0f);
            std::fill (fft_.begin(), fft_.end(), 0.0f);

            // The engine hands its history out through readSamples(): the last
            // num_samples values for one channel, oldest first. Offset 0 is the
            // most recent, which is what a live display wants.
            memory_->readSamples (fft_.data(), kFftSize, 0, 0);

            for (int i = 0; i < kFftSize; ++i)
            {
                // Hann, or a steady tone leaks into every neighbouring bin.
                const float w = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi
                                                        * (float) i / (float) (kFftSize - 1));
                fft_[(size_t) i] *= w;
            }

            vital::FFT<9>::transform()->transformRealForward (fft_.data());
            auto* bins = reinterpret_cast<std::complex<float>*> (fft_.data());
            const float scale = 1.0f / (float) kBins;

            for (int i = 0; i < kPoints; ++i)
            {
                const float t = (float) i / (float) (kPoints - 1);
                // 9 octaves over the band, the same log axis the wavetable SP
                // view uses so the two pictures read consistently.
                const float position = std::exp2 (t * 9.0f);
                const int bin = juce::jlimit (0, kBins - 1, (int) position);
                const float amp = std::abs (bins[bin]) * scale;
                const float db = vital::utils::magnitudeToDb (juce::jmax (1.0e-9f, amp));
                bands_[(size_t) i] = juce::jlimit (0.0f, 1.0f, (db + 78.0f) / 78.0f);
            }
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> area) override
        {
            if (area.getWidth() < 4.0f)
                return;

            const int best = (int) area.getWidth() / (kPoints * 2);
            const float gap = best >= 1 ? 1.0f : 0.0f;
            const float barW = juce::jmax (1.0f, area.getWidth() / (float) kPoints - gap);

            //  Asked before the bars are drawn, and of both the target and the
            //  release: a bar that is still falling from a note that ended must
            //  finish falling before the box says there is nothing to show.
            {
                float loudest = 0.0f;
                for (int i = 0; i < kPoints; ++i)
                    loudest = juce::jmax (loudest, bands_[(size_t) i], smoothed_[(size_t) i]);

                //  Asked before the bars are drawn, and of both the target and
                //  the release: a bar that is still falling from a note that
                //  ended must finish falling before the pane goes empty.
                if (loudest < 1.0e-4f)
                    return;
            }

            for (int i = 0; i < kPoints; ++i)
            {
                // Fast attack, slow release: a bar that fell as fast as the
                // transform changed would flicker rather than read.
                const float target = bands_[(size_t) i];
                float& shown = smoothed_[(size_t) i];
                shown = target > shown ? target : shown * 0.82f + target * 0.18f;

                const float h = shown * area.getHeight();
                if (h < 0.6f)
                    continue;

                const float x = area.getX() + (float) i * (barW + gap);
                g.setColour (accent_.base.withAlpha (0.35f + 0.6f * shown));
                g.fillRect (juce::Rectangle<float> (x, area.getBottom() - h, barW, h));
            }
        }

    private:
        static constexpr int kPoints = 56;
        const vital::StereoMemory* memory_ = nullptr;
        std::vector<float> bands_, smoothed_, fft_;
    };

    // ---- the level meter: the output, as one column -------------------------
    //
    //  This replaces the pair of pictures above on the desktop character, and the
    //  argument is geometry before it is taste. Those two are 36px bands: showing
    //  them made the window 76px taller at 1.0 and 171px taller at 1.5, and a
    //  character with a column of graphs under it stops reading as a character
    //  and starts reading as a very small mixer. A meter is 18px wide instead,
    //  which costs the window 18px of width and no height at all - it stands
    //  beside the character rather than under it.
    //
    //  It is also the one reading worth a permanent share of somebody's desktop:
    //  the waveform is a curiosity, the spectrum is a picture, but "how loud is
    //  this" is something you look at between notes.
    //
    //  One bar, not two. At this width a stereo pair is two 7px strips of 19
    //  segments each, and a ladder that thin reads as a seam down the middle of
    //  the meter rather than as two channels. Left and right are both measured
    //  and the louder of the two is drawn, which is what a peak meter is for.
    //
    //  Not an EngineView, deliberately: that base carries a caption, a plate, a
    //  modulation drop target and a set of draggable handles, and this has no
    //  parameter, nothing to drop on it, and no title. What it does share with
    //  every other view in this window is the pane it sits on, and that is drawn
    //  by the caller (MascotBody::drawGlassPane) so there is one glass surface in
    //  the window and not two that are nearly alike.
    class LevelMeterView : public juce::Component
    {
    public:
        explicit LevelMeterView (Accent accent) : accent_ (accent) { }

        // Pointer, not a copy: the engine rewrites this buffer on every block and
        // keeps 32768 samples of it - see vital::kAudioMemorySamples.
        void setMemory (const vital::StereoMemory* memory) { memory_ = memory; }

        //  Reads what the audio thread pushed since the last call, and moves the
        //  bar. Called from the window's 30 Hz timer: a meter is a reading, and a
        //  reading that updates faster than the eye can follow is noise.
        void update()
        {
            const double nowMs = juce::Time::getMillisecondCounterHiRes();

            //  Time, not ticks. The fall rate is the part the eye reads, and this
            //  timer is nominal 30 Hz: a host that stalls the message thread for
            //  200 ms must not make the bar fall at the old per-tick rate for the
            //  next four ticks and then jump.
            const float dt = juce::jlimit (0.0f, 0.2f,
                                           lastMs_ > 0.0 ? (float) ((nowMs - lastMs_) * 0.001)
                                                         : 1.0f / 30.0f);
            lastMs_ = nowMs;

            if (memory_ == nullptr)
            {
                shown_ = peakHold_ = 0.0f;
                clipMs_ = 0.0f;
                return;
            }

            //  Everything pushed since the last poll, taken from the memory's own
            //  write head. A fixed window is wrong in both directions: shorter
            //  than the gap between two polls steps over transients, and longer
            //  reads the same samples twice - which on a fast release is a bar
            //  that will not fall.
            const unsigned mask = (unsigned) memory_->getSize() - 1u;
            const unsigned head = memory_->getOffset();
            const unsigned delta = (head - lastHead_) & mask;
            lastHead_ = head;

            const int count = (int) juce::jmin (delta, (unsigned) memory_->getMaxPeriod());
            float peak = 0.0f;

            if (count >= 2)
            {
                if ((int) scratch_.size() < count)
                    scratch_.resize ((size_t) count);

                for (int channel = 0; channel < 2; ++channel)
                {
                    memory_->readSamples (scratch_.data(), count, 0, channel);

                    for (int i = 0; i < count; ++i)
                        peak = juce::jmax (peak, std::abs (scratch_[(size_t) i]));
                }
            }

            const float target = levelForPeak (peak);

            //  Instant attack, constant-rate release. A peak meter that eased in
            //  would hide the one thing it exists to show, and one that fell
            //  exponentially would crawl through the bottom segments for a second
            //  and read as stuck rather than as releasing.
            shown_ = target >= shown_ ? target
                                      : juce::jmax (target, shown_ - kFallPerSecond * dt);

            //  Peak hold. A transient that lasts two samples is one frame of a
            //  30 Hz meter - which is exactly the reading this is for, so the
            //  marker stays where it got to for a moment before coming down.
            if (target >= peakHold_)
            {
                peakHold_ = target;
                peakHoldMs_ = kHoldMs;
            }
            else if ((peakHoldMs_ -= dt * 1000.0f) <= 0.0f)
            {
                peakHold_ = juce::jmax (target, peakHold_ - kHoldFallPerSecond * dt);
            }

            //  Over. Latched for a moment, because a clip that clears as fast as
            //  the sample that caused it is a clip nobody ever sees.
            if (peak >= 1.0f)
                clipMs_ = kClipMs;
            else
                clipMs_ = juce::jmax (0.0f, clipMs_ - dt * 1000.0f);

            //  No repaint() here, and that is a correctness requirement rather
            //  than an optimisation.
            //
            //  This view is off the peer: the desk character paints it into its
            //  own image, by hand, once every tick (MascotBody::blitToWindow
            //  calls child->paint on each child) and uploads that image itself.
            //  On Windows MascotBody::paint deliberately draws nothing, so a
            //  repaint() from here buys no pixels - it marks the window dirty,
            //  the peer paints its own DIB (empty), uploads it, and the window
            //  is a hole until the next blit restores it.
            //
            //  Measured, not reasoned: with this call in place the window was
            //  blank for about a millisecond, thirty times a second - four
            //  blank samples in two seconds at a 91 Hz sampling rate, none at
            //  all with the meter switched off - and at 60 Hz composition
            //  roughly one frame in thirty landed on a hole. That is the
            //  "flashing" the character was doing. A view that is painted by
            //  its parent must not ask the peer to paint it.
        }

        void paint (juce::Graphics& g) override
        {
            auto area = getLocalBounds().toFloat();

            if (area.getWidth() < 6.0f || area.getHeight() < 16.0f)
                return;

            //  Inset proportionally, not by a constant: this component is sized by
            //  whatever step the window is at, so its own bounds are the only
            //  thing that knows how big it is - a constant inset is a hair at 2.0
            //  and a porthole at 1.0.
            const auto track = area.reduced (area.getWidth() * 0.19f, area.getHeight() * 0.02f);
            const float corner = track.getWidth() * 0.5f;

            //  The slot the segments sit in. Not decoration: a lit segment on a
            //  white desktop and the same segment on a black one read two
            //  different ways, and it is the dark ground - not the colour - that
            //  makes both of them read as being in front of something.
            g.setColour (juce::Colours::black.withAlpha (0.34f));
            g.fillRoundedRectangle (track, corner);

            //  The ladder. Segment height comes from the width and the count from
            //  the height, so the same drawing is 19 segments at 1.0 and 19 at
            //  2.0 - a fixed pitch would give 44 hairlines at the largest step.
            const float segH  = juce::jlimit (2.0f, 7.0f, track.getWidth() * 0.24f);
            const float gapH  = juce::jmax (1.0f, segH * 0.42f);
            const int   segs  = juce::jmax (4, (int) std::floor ((track.getHeight() + gapH)
                                                                 / (segH + gapH)));
            const float pitch = track.getHeight() / (float) segs;
            const float h     = juce::jmax (1.0f, pitch - gapH);
            const float inset = juce::jmax (1.0f, track.getWidth() * 0.16f);
            const float rad   = juce::jmin (h * 0.5f, track.getWidth() * 0.5f - inset);

            for (int i = 0; i < segs; ++i)
            {
                //  How much of this segment the bar has reached, as a fraction of
                //  the segment and not of the ladder. The ladder then has a
                //  moving edge instead of 19 cliffs, while the segments themselves
                //  stay where they are - which is what keeps it reading as LEDs
                //  rather than as a progress bar.
                const float lo   = (float) i / (float) segs;
                const float fill = juce::jlimit (0.0f, 1.0f, (shown_ - lo) * (float) segs);
                const float top  = (float) (i + 1) / (float) segs;
                const auto  box  = juce::Rectangle<float> (track.getX() + inset,
                                                           track.getBottom() - (float) (i + 1) * pitch
                                                               + gapH * 0.5f,
                                                           track.getWidth() - inset * 2.0f, h);

                //  Unlit is a single neutral, not the track colour plus a
                //  highlight: mid-grey is the one value that contrasts with both
                //  a white and a black wallpaper, and the pair of hairlines the
                //  glass pane uses to survive both ends of that range would be
                //  two lines per segment here.
                g.setColour (fill > 0.0f ? zoneColour (top).withAlpha (0.34f + 0.66f * fill)
                                         : juce::Colours::white.withAlpha (0.12f));
                g.fillRoundedRectangle (box, rad);
            }

            //  The peak. One hairline across the slot, drawn over the ladder
            //  rather than beside it - there is no room for a second column, and
            //  a marker you have to look for is not a marker.
            if (peakHold_ > 0.012f)
            {
                const float y = track.getBottom() - peakHold_ * track.getHeight();

                g.setColour (juce::Colours::white.withAlpha (0.88f));
                g.fillRoundedRectangle (juce::Rectangle<float> (track.getX() + inset * 0.5f,
                                                               y - h * 0.28f,
                                                               track.getWidth() - inset,
                                                               juce::jmax (1.0f, h * 0.55f)),
                                        juce::jmax (0.5f, h * 0.28f));
            }

            //  And the overload, around the slot rather than at the top of it: a
            //  red cap over a ladder reading -30 dB would be a picture of the
            //  level, and the level is not what the latch is saying.
            if (clipMs_ > 0.0f)
            {
                g.setColour (osui::kRemove.withAlpha (0.9f));
                g.drawRoundedRectangle (track.reduced (0.5f), corner,
                                        juce::jmax (1.0f, track.getWidth() * 0.10f));
            }
        }

    private:
        //  -60 dB at the bottom, 0 at the top. Linear would put nine tenths of the
        //  ladder's travel inside the top 10 dB, so a patch at a healthy level and
        //  a patch at a quiet one would look nearly the same.
        static float levelForPeak (float peak)
        {
            if (peak <= 1.0e-6f)
                return 0.0f;

            const float db = 20.0f * std::log10 (peak);
            return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
        }

        //  Three zones with hard edges, because that is what a ladder is made of:
        //  hardware meters are three kinds of LED, not a gradient, and blending
        //  violet into amber in RGB goes through a dusty pink that reads as a
        //  colour fault on two adjacent segments.
        //
        //  The safe zone is the skin's own voice accent rather than a green, so
        //  the meter belongs to the plugin it meters and a skin that recolours
        //  the accent recolours this. The two hot zones are the palette's own
        //  amber and red - the same ones every warning in this UI uses, so "too
        //  loud" is the colour this UI already uses for "wrong".
        juce::Colour zoneColour (float at) const
        {
            if (at > 0.90f) return osui::kRemove;
            if (at > 0.78f) return osui::kWarning;
            return accent_.base;
        }

        //  In normalised units per second. The ladder spans 60 dB, so 0.82 is
        //  about 50 dB/s - the release of a peak meter rather than of a VU.
        static constexpr float kFallPerSecond     = 0.82f;
        static constexpr float kHoldFallPerSecond = 1.75f;
        static constexpr float kHoldMs            = 1000.0f;
        static constexpr float kClipMs            = 1200.0f;

        Accent accent_;
        const vital::StereoMemory* memory_ = nullptr;
        std::vector<float> scratch_;
        unsigned lastHead_ = 0;
        double   lastMs_   = 0.0;
        float    shown_    = 0.0f;
        float    peakHold_ = 0.0f;
        float    peakHoldMs_ = 0.0f;
        float    clipMs_     = 0.0f;
    };
}
