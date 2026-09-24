#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "ControlCells.h"
#include "OpenSynthTheme.h"
#include "futils.h"
#include "line_generator.h"
#include "wavetable.h"
#include "sample_source.h"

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
    // Escape hatch for bisecting engine-read crashes: setting OPEN_SYNTH_NO_VIEWS
    // makes the editor skip every header view, so engine-only faults can be told
    // apart from ones the views provoke. Read once, at first use.
    inline bool viewsDisabled()
    {
        static const bool disabled =
            juce::SystemStats::getEnvironmentVariable ("OPEN_SYNTH_NO_VIEWS", "").isNotEmpty();
        return disabled;
    }

    // Used by the preset-load trace in PluginProcessor to say which thread a load
    // ran on - a crash there leaves no other evidence behind.
    inline juce::String threadLabel()
    {
        auto* thread = juce::Thread::getCurrentThread();
        return thread != nullptr ? thread->getThreadName() : juce::String ("non-juce thread");
    }

    // SettableTooltipClient is what provides setTooltip() - a bare Component
    // has no tooltip support of its own.
    class EngineView : public juce::Component,
                       public SyncCell,
                       public juce::SettableTooltipClient
    {
    public:
        EngineView (OpenSynthAudioProcessor& p, Accent accent)
            : proc_ (p), accent_ (accent)
        {
            setInterceptsMouseClicks (false, false);
        }

        void resized() override
        {
            plot_ = getLocalBounds().toFloat().reduced (3.0f);
            plot_.removeFromTop (kCaptionH);
        }

        void paint (juce::Graphics& g) override
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);

            g.setColour (osui::kTextBg);
            g.fillRoundedRectangle (full, 4.0f);
            g.setColour (osui::kBody.withAlpha (0.55f));
            g.drawRoundedRectangle (full, 4.0f, 1.0f);

            if (caption_.isNotEmpty())
            {
                g.setColour (accent_.base.withAlpha (0.9f));
                g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
                g.drawText (caption_, full.removeFromTop (kCaptionH).reduced (5.0f, 0.0f),
                            juce::Justification::centredLeft, false);
            }

            drawPlot (g, plot_);
        }

    protected:
        virtual void drawPlot (juce::Graphics&, juce::Rectangle<float> area) = 0;

        void setCaption (juce::String text)
        {
            if (text == caption_)
                return;
            caption_ = std::move (text);
            repaint();
        }

        static constexpr float kCaptionH = 11.0f;

        OpenSynthAudioProcessor& proc_;
        Accent accent_;
        juce::Rectangle<float> plot_;
        juce::String caption_;
    };

    // ========================================================================
    //  Wavetable waveform.
    //  Engine-side this is a table of up to 256 frames of 2048 samples; the
    //  "wave frame" parameter picks the frame, and dragging the picture moves
    //  it - the gesture Serum and Vital both use.
    // ========================================================================
    class WaveView : public EngineView
    {
    public:
        WaveView (OpenSynthAudioProcessor& p, int oscNumber)
            : EngineView (p, kAccentOsc),
              osc_ (oscNumber),
              frameParam_ ("osc_" + std::to_string (oscNumber) + "_wave_frame")
        {
            setInterceptsMouseClicks (true, false);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            setTooltip ("Drag left and right to scrub the wavetable frame");
            syncFromEngine();
        }

        void syncFromEngine() override
        {
            auto* table = proc_.engine().getWavetable (osc_ - 1);
            if (table == nullptr)
                return;

            const auto* data = table->getAllData();
            const int frames = (data != nullptr) ? data->num_frames : 0;
            if (frames <= 0)
                return;

            const int frame = juce::jlimit (0, frames - 1,
                                            juce::roundToInt (engineRawValue (proc_, frameParam_)));

            // The frame number alone is not enough: loading a preset can put
            // different waveform data behind the same frame and frame count.
            // The engine bumps a version whenever the table is rebuilt - and the
            // name is compared too, because one 256-frame table swapping for
            // another would otherwise leave the caption naming the old file.
            const int version = table->getVersion();
            const juce::String tableName = juce::String (table->getName()).trim();
            if (frame == shownFrame_ && frames == shownFrames_ && version == shownVersion_
                && tableName == shownName_)
                return;

            const vital::mono_float* buffer = table->getBuffer (frame);
            if (buffer == nullptr)
                return;

            wave_.assign (buffer, buffer + (size_t) vital::Wavetable::kWaveformSize);
            shownFrame_ = frame;
            shownFrames_ = frames;
            shownVersion_ = version;
            shownName_ = tableName;

            // A one-frame table is the engine's default, not a broken one, so
            // say so rather than showing "FRAME 1 / 1" and inviting the question.
            // The name leads: the wavetable lives outside the preset, so seeing
            // which one loaded is how a missing or wrong reference shows up.
            const juce::String position = frames > 1
                ? "FRAME " + juce::String (frame + 1) + " / " + juce::String (frames)
                : juce::String ("SINGLE FRAME");
            setCaption (tableName.isEmpty() ? position : tableName + "   " + position);
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override { scrubTo ((float) e.position.x); }
        void mouseDrag (const juce::MouseEvent& e) override { scrubTo ((float) e.position.x); }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (wave_.empty() || r.getWidth() < 4.0f || r.getHeight() < 6.0f)
                return;

            const float midY = r.getCentreY();
            const float halfH = r.getHeight() * 0.46f;

            g.setColour (osui::kBody.withAlpha (0.35f));
            g.drawHorizontalLine ((int) midY, r.getX(), r.getRight());

            const int n = (int) wave_.size();
            const int steps = juce::jmax (2, (int) r.getWidth());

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

            g.setColour (accent_.base.withAlpha (0.25f));
            g.strokePath (p, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved));
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved));
        }

    private:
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
        std::vector<float> wave_;
        int shownFrame_ = -1;
        int shownFrames_ = -1;
        int shownVersion_ = -1;
        juce::String shownName_;
    };

    // ========================================================================
    //  Envelope shape.
    //  Six times and three curve powers are enough to draw the whole thing, so
    //  this needs nothing from the engine beyond the parameter values.
    // ========================================================================
    class EnvCurveView : public EngineView
    {
    public:
        EnvCurveView (OpenSynthAudioProcessor& p, int envNumber)
            : EngineView (p, kAccentEnv),
              prefix_ ("env_" + std::to_string (envNumber) + "_")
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
            s.sustain = engineRawValue (proc_, prefix_ + "sustain");
            s.attackPower  = engineRawValue (proc_, prefix_ + "attack_power");
            s.decayPower   = engineRawValue (proc_, prefix_ + "decay_power");
            s.releasePower = engineRawValue (proc_, prefix_ + "release_power");

            if (s.sameAs (shape_))
                return;

            shape_ = s;
            setCaption (captionFor (s));
            repaint();
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            const float total = shape_.delay + shape_.attack + shape_.hold
                              + shape_.decay + shape_.release;
            if (total <= 1.0e-5f || r.getWidth() < 8.0f || r.getHeight() < 6.0f)
                return;

            const float yBottom = r.getBottom() - 1.0f;
            const float yTop    = r.getY() + 1.0f;
            const float sustain = juce::jlimit (0.0f, 1.0f, shape_.sustain);
            const float sustainY = yBottom - (yBottom - yTop) * sustain;

            auto xAt = [&] (float t) { return r.getX() + r.getWidth() * t / total; };
            auto yAt = [&] (float value) { return yBottom - (yBottom - yTop) * value; };

            juce::Path p;
            p.startNewSubPath (xAt (0.0f), yAt (0.0f));

            // delay: flat at zero
            p.lineTo (xAt (shape_.delay), yAt (0.0f));

            // attack: 0 -> 1. Vital shapes it with powerScale(1 - t) because it
            // draws top-down; here the segment is travelled bottom-up, so the
            // mirrored form is what matches the engine.
            {
                const float x0 = xAt (shape_.delay);
                const float x1 = xAt (shape_.delay + shape_.attack);
                constexpr int steps = 20;
                for (int i = 1; i <= steps; ++i)
                {
                    const float t = (float) i / (float) steps;
                    const float value = 1.0f - vital::futils::powerScale (1.0f - t, shape_.attackPower);
                    p.lineTo (x0 + (x1 - x0) * t, yAt (value));
                }
            }

            // hold: flat at the top
            p.lineTo (xAt (shape_.delay + shape_.attack + shape_.hold), yAt (1.0f));

            // decay: 1 -> sustain
            {
                const float x0 = xAt (shape_.delay + shape_.attack + shape_.hold);
                const float x1 = xAt (shape_.delay + shape_.attack + shape_.hold + shape_.decay);
                constexpr int steps = 20;
                for (int i = 1; i <= steps; ++i)
                {
                    const float t = (float) i / (float) steps;
                    const float value = 1.0f - (1.0f - sustain) * vital::futils::powerScale (t, shape_.decayPower);
                    p.lineTo (x0 + (x1 - x0) * t, yAt (value));
                }
            }

            // release: sustain -> 0
            {
                const float x0 = xAt (shape_.delay + shape_.attack + shape_.hold + shape_.decay);
                const float x1 = xAt (total);
                constexpr int steps = 20;
                for (int i = 0; i <= steps; ++i)
                {
                    const float t = (float) i / (float) steps;
                    const float value = sustain * (1.0f - vital::futils::powerScale (t, shape_.releasePower));
                    p.lineTo (x0 + (x1 - x0) * t, yAt (value));
                }
            }

            // the sustain level, so the flat part reads as a level and not a gap
            g.setColour (osui::kBody.withAlpha (0.4f));
            g.drawHorizontalLine ((int) sustainY, r.getX(), r.getRight());

            juce::Path filled (p);
            filled.lineTo (r.getRight(), yBottom);
            filled.lineTo (r.getX(), yBottom);
            filled.closeSubPath();

            g.setColour (accent_.base.withAlpha (0.16f));
            g.fillPath (filled);
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                         juce::PathStrokeType::rounded));
        }

    private:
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

        // Time parameters are stored as a compressed value and shown in seconds,
        // so the drawing has to ask for the displayed form or the segments come
        // out wildly the wrong length.
        float secondsFor (const std::string& name) const
        {
            const float raw = engineRawValue (proc_, name);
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
        Shape shape_;
    };

    // ========================================================================
    //  LFO shape.
    //  The shape is not a parameter - it is a curve held by the engine's
    //  LineGenerator - so this one reads the engine rather than the table.
    // ========================================================================
    class LfoShapeView : public EngineView
    {
    public:
        LfoShapeView (OpenSynthAudioProcessor& p, int lfoNumber)
            : EngineView (p, kAccentLfo), lfo_ (lfoNumber)
        {
            syncFromEngine();
        }

        void syncFromEngine() override
        {
            auto* generator = proc_.engine().getLfoSource (lfo_ - 1);
            if (generator == nullptr)
                return;

            const int resolution = generator->resolution();
            const vital::mono_float* buffer = generator->getBuffer();
            if (resolution <= 1 || buffer == nullptr)
                return;

            if ((int) shape_.size() == resolution
                && std::equal (shape_.begin(), shape_.end(), buffer))
                return;

            shape_.assign (buffer, buffer + (size_t) resolution);
            repaint();
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (shape_.size() < 2 || r.getWidth() < 4.0f || r.getHeight() < 6.0f)
                return;

            g.setColour (osui::kBody.withAlpha (0.35f));
            g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());

            const int n = (int) shape_.size();
            juce::Path p;
            for (int i = 0; i < n; ++i)
            {
                const float v = juce::jlimit (0.0f, 1.0f, shape_[(size_t) i]);
                const float x = r.getX() + r.getWidth() * (float) i / (float) (n - 1);
                const float y = r.getBottom() - r.getHeight() * v;
                if (i == 0)
                    p.startNewSubPath (x, y);
                else
                    p.lineTo (x, y);
            }

            g.setColour (accent_.base.withAlpha (0.25f));
            g.strokePath (p, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved));
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved));
        }

    private:
        int lfo_;
        std::vector<float> shape_;
    };

    // ========================================================================
    //  Loaded noise sample.
    //  The noise layer is a sample, not a wavetable, and a preset only names the
    //  file - so the useful facts are which file actually loaded, how long it is
    //  and its envelope. A reference that could not be resolved leaves the
    //  engine's empty sample, and the caption says so instead of drawing nothing.
    // ========================================================================
    class SampleView : public EngineView
    {
    public:
        explicit SampleView (OpenSynthAudioProcessor& p) : EngineView (p, kAccentOsc)
        {
            setTooltip ("The noise layer's sample, loaded from outside the preset");
            syncFromEngine();
        }

        void syncFromEngine() override
        {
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
            const float* src = drawLength > 0 ? sample->buffer() : nullptr;
            if (src != nullptr)
            {
                constexpr int kPoints = 320;         // one peak per drawn column
                peaks_.resize ((size_t) kPoints);
                for (int i = 0; i < kPoints; ++i)
                {
                    const int from = (int) ((juce::int64) i * drawLength / kPoints);
                    const int to = juce::jmax (from + 1,
                                               (int) ((juce::int64) (i + 1) * drawLength / kPoints));
                    float peak = 0.0f;
                    for (int j = from; j < to && j < drawLength; ++j)
                        peak = juce::jmax (peak, std::abs (src[j]));
                    peaks_[(size_t) i] = peak;
                }
            }

            if (name.isEmpty() && length <= 0)
            {
                setCaption ("NO SAMPLE");
            }
            else
            {
                const juce::String ms (rate > 0 ? 1000.0 * length / rate : 0.0, 0);
                setCaption ((name.isEmpty() ? juce::String ("SAMPLE") : name)
                            + "   " + juce::String (length) + " @ "
                            + juce::String (rate / 1000.0, 1) + "k   " + ms + " ms");
            }
            repaint();
        }

    protected:
        void drawPlot (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            if (peaks_.empty() || r.getWidth() < 4.0f || r.getHeight() < 6.0f)
                return;

            const int n = (int) peaks_.size();
            const float midY = r.getCentreY();
            const float halfH = r.getHeight() * 0.46f;
            auto ampAt = [&](int i) { return juce::jlimit (0.0f, 1.0f, peaks_[(size_t) i]); };
            auto xAt = [&](int i)
            {
                return r.getX() + r.getWidth() * (float) i / (float) juce::jmax (1, n - 1);
            };

            g.setColour (osui::kBody.withAlpha (0.35f));
            g.drawHorizontalLine ((int) midY, r.getX(), r.getRight());

            juce::Path p;
            p.startNewSubPath (xAt (0), midY - ampAt (0) * halfH);
            for (int i = 1; i < n; ++i)
                p.lineTo (xAt (i), midY - ampAt (i) * halfH);
            for (int i = n - 1; i >= 0; --i)
                p.lineTo (xAt (i), midY + ampAt (i) * halfH);
            p.closeSubPath();

            g.setColour (accent_.base.withAlpha (0.30f));
            g.fillPath (p);
            g.setColour (accent_.base);
            g.strokePath (p, juce::PathStrokeType (1.0f));
        }

    private:
        std::vector<float> peaks_;
        int shownLength_ = -1;
        int shownRate_ = -1;
        juce::String shownName_;
    };
}
