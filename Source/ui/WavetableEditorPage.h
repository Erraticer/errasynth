#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

#include "ControlWidgets.h"          // engineRawValue / engineDrivenValue
#include "ErraSynthTheme.h"
#include "ModDrag.h"                 // moddrag::trace / traceEnabled
#include "futils.h"                  // vital::utils::magnitudeToDb
#include "fourier_transform.h"       // vital::FFT<> - the transform WaveFrame uses
#include "wavetable.h"
#include "wavetable_creator.h"
#include "wavetable_group.h"
#include "wavetable_component.h"
#include "wavetable_component_factory.h"
#include "wavetable_keyframe.h"
#include "wave_source.h"             // WaveSource / WaveSourceKeyframe - the first editable picture

// ============================================================================
//  The wavetable editor, drawn by us (O-1d, 方案 A).
//
//  What this replaces
//  ------------------
//  Until now, double clicking an oscillator's picture opened
//  WavetableEditorOverlay: a host for *Vital's own* WavetableEditSection, GL
//  context and all. That page cannot be made to read correctly here, and the
//  reason is structural rather than cosmetic:
//
//    * `SynthSection::setSkinValues(skin, top_level)` is the HOST's job
//      (synth_section.cpp:102-110). It is what puts the skin's colours into
//      `value_lookup_` and into each component's colour table. With no caller,
//      `findValue()` returns 0 and `findColour()` falls through to white - so
//      the section's two `BarRenderer`s (frequency_amplitudes_ /
//      frequency_phases_) push pure `#ffffff` into their shader uniform
//      (`bar_renderer.cpp:133`) and draw as a solid slab and a barcode.
//    * Those two renderers draw one bar per bin at `max(4 / width,
//      2 / num_points)` px (`bar_renderer.cpp:138-139`). A frame is 2048
//      samples, so ~1024 bins land on ~1030px: 4px bars on 1px slots, i.e.
//      four-fold overlap. Even given the right colours it is not readable.
//    * The section's context runs with `setComponentPaintingEnabled(false)`
//      (full_interface.cpp:250), so a JUCE child of the host - a close button,
//      for instance - is covered by the section's own GL output. That is why
//      the page had no visible way out.
//
//  So the picture is redrawn here, against our own palette and metrics, and the
//  engine data comes from the same places Vital's own editor reads it. The GL
//  host and its `open_gl_component.cpp` anchor patch are then only needed by
//  `ERRA_SYNTH_WT_EDIT`, which stays as that patch's regression test.
//
//  What writes, and what does not
//  ------------------------------
//  The first stage of O-1d was read-only: it wrote exactly one thing back, the
//  frame index, through the same `setControlValue` path the oscillator's own
//  picture uses for its scrub. The second stage starts with the one picture a
//  table is *for* - a Wave Source's own waveform - so selecting that component
//  turns the plot into its canvas and a drag draws into it.
//
//  The rule the first stage set still holds for everything else: a control that
//  looks live and is not is worse than no control at all. Adding, removing,
//  reordering and re-parameterising *components* is therefore still absent; a
//  row's action button is still drawn only when the editor installed a handler
//  for it (`onRowMenu`); and the plot only draws when the selection is something
//  it can actually store - on any other component it stays a picture, and says
//  so rather than swallowing the drag.
//
//  The write is direct: the keyframe's time domain is edited and the creator is
//  re-rendered, which is exactly how Vital's own editor does it
//  (`WaveSourceOverlay::valuesChanged` -> `WavetableCreator::render`). The audio
//  thread only ever reads the rendered table, so the same split holds here - a
//  drag re-renders the frame on screen, a release re-renders the table
//  (`wavetable_edit_section.cpp:469-478`).
//
//  Layout
//  ------
//  The vertical budget is the page and the regions are declared in one place,
//  in the order they are laid out, so no region has to negotiate with another:
//
//    44 title + 22 frame header + 270 waveform + 68 context
//      + 66 amplitude + 6 + 66 phase + 22 ruler + 137 timeline = 701
//
//  701 is `metrics::kHeight`. The timeline is the remainder rather than a ninth
//  constant - see the note at the constants below.
// ============================================================================
namespace osui
{
    class WavetableEditorPage : public juce::Component
    {
    public:
        WavetableEditorPage (ErraSynthAudioProcessor& proc, int oscIndex)
            : proc_ (proc),
              osc_ (juce::jlimit (0, 3, oscIndex)),
              frameParam_ ("osc_" + std::to_string (osc_ + 1) + "_wave_frame")
        {
            setWantsKeyboardFocus (true);
        }

        // ---- callbacks the editor installs ----------------------------------
        //  Close through the editor, not from inside this class: this object
        //  calls whatever destroys it, so it cannot delete itself inside its own
        //  event handler (the same rule the overlay documents).
        std::function<void()> onClose;

        // Stage two. Null until the editor wires them, and the controls that
        // would use them are not drawn while they are null.
        std::function<void (int groupIndex)> onAddComponent;
        std::function<void (int groupIndex, int componentIndex)> onRowMenu;

        // ---- engine -> screen ------------------------------------------------
        void syncFromEngine()
        {
            auto* table = proc_.engine().getWavetable (osc_);

            const auto* data = table != nullptr ? table->getAllData() : nullptr;
            const int frames = data != nullptr ? data->num_frames : 0;
            const int version = table != nullptr ? table->getVersion() : -1;
            const juce::String name = table != nullptr
                ? juce::String (table->getName()).trim() : juce::String();

            // The frame comes from the *driven* value, not the raw one: an LFO
            // on osc_1_wave_frame never changes the parameter, and a picture
            // that read the raw value would sit still while the oscillator
            // swept. Same read the oscillator's own WaveView makes.
            const float raw = engineRawValue (proc_, frameParam_);
            const float driven = engineDrivenValue (proc_, frameParam_, raw);
            const int frame = frames > 0
                ? juce::jlimit (0, frames - 1, juce::roundToInt (driven)) : 0;

            const bool dataChanged = (version != version_ || frames != frames_
                                      || name != tableName_);

            frames_ = frames;
            frame_ = frames > 0 ? juce::jlimit (0, frames - 1, frame_) : 0;
            version_ = version;
            tableName_ = name;

            if (dataChanged)
            {
                rebuildFrameData (table, frames);
                shownFrame_ = -1;
            }

            // The waveform and both spectra follow the frame, so they are
            // rebuilt when it moves - not only when the table changes.
            if (table != nullptr && frame != shownFrame_)
            {
                readFrame (table, frame);
                rebuildSpectra();
                shownFrame_ = frame;
            }

            if (frame != frame_)
                frame_ = frames > 0 ? frame : 0;

            rebuildRows();
            publishGeometry();

            if (dataChanged || frame != lastPaintedFrame_ || rowsChanged_)
            {
                lastPaintedFrame_ = frame;
                rowsChanged_ = false;
                repaint();
            }
        }

        // ---- layout ---------------------------------------------------------
        //  The vertical budget is the page. `metrics::kHeight` is 701 - that is
        //  arithmetically 34 + 24 + 311 + 256 + 76, and it is what the editor
        //  sets its size to - so the eight fixed regions are chosen to leave the
        //  timeline a usable remainder rather than the other way round:
        //
        //    44 + 22 + 270 + 68 + 66 + 6 + 66 + 22 = 564, timeline = 137
        //
        //  Making the timeline the remainder rather than a ninth constant means
        //  a change to kHeight moves it and cannot push the page over the bottom
        //  of the editor - the failure mode of a hand-summed layout, where one
        //  region grows and the last one silently hangs off the edge.
        //
        //  The 6 is the gap between the two spectra: they are two panels, and
        //  butting them together made them read as one picture with a seam in it.
        static constexpr int kTitleH      = 44;
        static constexpr int kHeaderH     = 22;
        static constexpr int kWaveH       = 270;
        static constexpr int kContextH    = 68;
        static constexpr int kSpectrumH   = 66;
        static constexpr int kSpectrumGap = 6;
        static constexpr int kRulerH      = 22;

        static constexpr int kFixedH = kTitleH + kHeaderH + kWaveH + kContextH
                                     + kSpectrumH + kSpectrumGap + kSpectrumH + kRulerH;
        static constexpr int kTimelineH = osui::metrics::kHeight - kFixedH;

        // Five component rows (5 x 22) and five rows of grid cells (5 x 21 plus
        // the gaps, which is 118) have to fit inside the timeline with the two
        // panels' own margins. Below this the list is one row and the grid is
        // unreadable, so it is a floor rather than a preference.
        static_assert (kTimelineH >= 132,
                       "the wavetable editor's timeline has no room left");

        static constexpr int kSideMargin  = 10;   // content inset, both sides
        static constexpr int kGridCols    = 16;
        static constexpr int kGridRows    = 5;
        static constexpr int kGridCells   = kGridCols * kGridRows;
        static constexpr int kNumBars     = 64;   // bins aggregated into one bar
        static constexpr int kThumbPoints = 13;
        static constexpr int kRowH        = 22;
        static constexpr int kCellGap     = 2;

        void resized() override
        {
            auto r = getLocalBounds();

            titleR_    = r.removeFromTop (kTitleH);
            headerR_   = r.removeFromTop (kHeaderH);
            waveR_     = r.removeFromTop (kWaveH);
            contextR_  = r.removeFromTop (kContextH);
            // The two spectra are panels, so they take the same side margin the
            // waveform's content does - a panel that ran edge to edge would make
            // the page read as three different widths.
            ampR_      = r.removeFromTop (kSpectrumH).reduced (kSideMargin, 0);
            r.removeFromTop (kSpectrumGap);
            phaseR_    = r.removeFromTop (kSpectrumH).reduced (kSideMargin, 0);
            rulerR_    = r.removeFromTop (kRulerH);
            timelineR_ = r;

            const auto content = waveR_.reduced (kSideMargin, 10);
            sliderR_ = content.withWidth (14);
            plotR_   = content.withTrimmedLeft (42);

            listR_ = timelineR_.withWidth (260).reduced (kSideMargin, 0);
            gridR_ = timelineR_.withTrimmedLeft (276).withTrimmedRight (10);

            closeR_ = { titleR_.getRight() - 40, titleR_.getY() + 7, 30, 30 };
            pillR_  = { titleR_.getCentreX() - 150, titleR_.getY() + 9, 300, 26 };

            updateDerivedGeometry();
            publishGeometry();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (kPageBg);

            paintTitleBar (g);
            paintFrameHeader (g);
            paintWaveform (g);
            paintContextBar (g);
            paintSpectrum (g, ampR_, false);
            paintSpectrum (g, phaseR_, true);
            paintRuler (g);
            paintTimeline (g);
        }

        // ---- mouse ----------------------------------------------------------
        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();
            const bool close = closeR_.contains (p);
            const int seg = segmentedAt (p);
            const int row = rowAt (p);
            const int cell = cellAt (p);

            if (close != hoverClose_ || seg != hoverSeg_
                || row != hoverRow_ || cell != hoverCell_)
            {
                hoverClose_ = close;
                hoverSeg_ = seg;
                hoverRow_ = row;
                hoverCell_ = cell;
                repaint();
            }

            // A canvas that can be drawn on says so with the cursor, the way a
            // text field does - and this plot is the only region on the page
            // whose cursor is not the generic hand.
            setMouseCursor (plotR_.contains (p) && editKeyframe() != nullptr
                            ? juce::MouseCursor::CrosshairCursor
                            : (close || seg >= 0 || row >= 0 || cell >= 0
                                   ? juce::MouseCursor::PointingHandCursor
                                   : juce::MouseCursor::NormalCursor));
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverClose_ || hoverSeg_ >= 0 || hoverRow_ >= 0 || hoverCell_ >= 0)
            {
                hoverClose_ = false;
                hoverSeg_ = -1;
                hoverRow_ = -1;
                hoverCell_ = -1;
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();

            if (closeR_.contains (p))
            {
                if (onClose != nullptr)
                    onClose();
                return;
            }

            if (const int seg = segmentedAt (p); seg >= 0)
            {
                applySegment (seg);
                return;
            }

            // The frame slider is a drag, not a click: the press jumps to the
            // pointer and the drag tracks it, the way every position bar behaves
            // (WaveFrameBar does the same).
            if (sliderR_.contains (p))
            {
                draggingSlider_ = true;
                applySlider (p.y);
                return;
            }

            // The wave source canvas. A press inside the plot draws when the
            // selection is something this page can store - see the banner. The
            // press writes its own sample straight away, so a single click is a
            // one-sample edit rather than a gesture that needs a drag to do
            // anything at all.
            if (plotR_.contains (p) && editKeyframe() != nullptr)
            {
                if (e.mods.isPopupMenu())
                {
                    showWaveMenu();
                    return;
                }

                paintIndex_ = waveIndexAt (p.x);
                paintValue_ = waveValueAt (p.y);
                paintTo (paintIndex_, paintIndex_, paintValue_, paintValue_);
                return;
            }

            if (listR_.contains (p))
            {
                if (const int row = rowAt (p); row >= 0)
                {
                    selectRow (row);
                    return;
                }
                if (! addR_.isEmpty() && addR_.contains (p)
                    && onAddComponent != nullptr && addGroup_ >= 0)
                    onAddComponent (addGroup_);
                return;
            }

            if (gridR_.contains (p))
            {
                if (const int cell = cellAt (p); cell >= 0)
                    applyCell (cell);
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (draggingSlider_)
            {
                applySlider (e.getPosition().y);
                return;
            }

            // Drawing tracks the pointer rather than a line back to where the
            // press landed: each event fills the span between the previous
            // sampled index and this one, so the curve follows the path the hand
            // took. That is what Vital's editor does - its changeValues() fills
            // by slope between the last edited point and the current one - and
            // it is why a fast drag lands a continuous curve instead of a dotted
            // line of samples nobody passed through.
            if (paintIndex_ >= 0 && editKeyframe() != nullptr)
            {
                const auto p = e.getPosition();
                const int index = waveIndexAt (p.x);
                const float value = waveValueAt (p.y);

                if (index != paintIndex_)
                {
                    paintTo (paintIndex_, index, paintValue_, value);
                    paintIndex_ = index;
                }

                paintValue_ = value;
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            draggingSlider_ = false;

            if (paintIndex_ >= 0)
            {
                paintIndex_ = -1;

                // The whole table now, not just the frame the drag kept current:
                // a release is the point at which the edit has to be true
                // everywhere, because an oscillator can be reading any frame.
                if (auto* creator = proc_.engine().getWavetableCreator (osc_); creator != nullptr)
                    creator->render();

                shownFrame_ = -1;      // the next sync reads the new table back
                published_.clear();    // and republish, so a probe sees the curve
                repaint();
            }
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::escapeKey)
            {
                if (onClose != nullptr)
                    onClose();
                return true;
            }

            // Left/right walk the frame. That is the one axis this page owns,
            // and the write is the same one the slider makes.
            if (key == juce::KeyPress::leftKey)
            {
                writeFrame (frame_ - 1);
                return true;
            }
            if (key == juce::KeyPress::rightKey)
            {
                writeFrame (frame_ + 1);
                return true;
            }

            return false;
        }

        // ---- what the probe needs -------------------------------------------
        //  The layout is published rather than derived by a test, for the reason
        //  the rest of the editor does it: a rectangle worked out from the
        //  layout constants goes wrong the moment one of them moves, and it goes
        //  wrong silently. Coordinates are logical.
        void publishGeometry()
        {
            if (! moddrag::traceEnabled() || ! isShowing())
                return;

            // The frame is part of the stamp, not just part of the line: the
            // curve published below is the keyframe *nearest this frame*, so a
            // frame move changes which keyframe the line describes even while
            // the table itself is untouched. Without it here the line would sit
            // stale at the old frame's answer - and a trace that reports the
            // engine's answer has to stop reporting the previous one.
            const juce::String stamp = getScreenBounds().toString()
                                     + " v" + juce::String (version_)
                                     + " f" + juce::String (frames_)
                                     + " F" + juce::String (frame_)
                                     + " n" + juce::String ((int) rows_.size())
                                     + " s" + juce::String (selGroup_) + ":" + juce::String (selComp_);
            if (stamp == published_)
                return;
            published_ = stamp;

            // Reaches are republished on every geometry change, and the frame
            // rides along so a test can watch the picture follow it.
            moddrag::trace ("wtedit  osc " + juce::String (osc_ + 1)
                            + "  screen " + getScreenBounds().toString()
                            + "  frames " + juce::String (frames_)
                            + "  frame " + juce::String (frame_)
                            + "  rows " + juce::String ((int) rows_.size())
                            + "  sel " + (selName_.isEmpty() ? juce::String ("-") : selName_)
                            + "  table " + tableName_);
            moddrag::trace ("wteditbox  close " + closeR_.toString()
                            + "  slider " + sliderR_.toString()
                            + "  plot " + plotR_.toString()
                            + "  amp " + ampR_.toString()
                            + "  phase " + phaseR_.toString()
                            + "  list " + listR_.toString()
                            + "  grid " + gridR_.toString()
                            + "  cell0 " + cellRect (0).toString()
                            + "  cell79 " + cellRect (kGridCells - 1).toString());

            // The canvas's own state, for the same reason the rectangles are
            // published: a probe has to read the engine's answer rather than the
            // one it was hoping for. The curve is sampled rather than dumped -
            // 2048 floats per poll would swamp the trace file - and the question
            // a test asks is whether a drag moved it at all, which 32 points
            // answer. `drawable` is the page's own verdict on whether that drag
            // would have gone anywhere.
            auto* source = selectedWaveSource();
            auto* keyframe = editKeyframe();

            juce::String curve ("wtcurve  osc " + juce::String (osc_ + 1)
                                + "  frame " + juce::String (frame_)
                                + "  frames " + juce::String (frames_)
                                + "  drawable " + (keyframe != nullptr ? "1" : "0")
                                + "  sel " + (selName_.isEmpty() ? juce::String ("-") : selName_));

            if (source != nullptr)
            {
                curve += "  kf " + juce::String (juce::jmax (1, source->numFrames()));

                // Which keyframe a drag would actually reach, and where it sits
                // on the frame axis. With one keyframe this is trivially 1; with
                // several it is the page's own answer to "nearest to the frame
                // the oscillator is reading", and a probe has to read that
                // answer rather than assume the first keyframe is the one.
                const int index = editKeyframeIndex();
                auto* picked = index >= 0 ? source->getKeyframe (index) : nullptr;

                if (picked != nullptr)
                    curve += "  kfi " + juce::String (index + 1)
                             + "  kfpos " + juce::String (picked->position());
            }

            if (keyframe != nullptr)
            {
                auto* frame = keyframe->wave_frame();
                if (frame != nullptr)
                {
                    const int size = vital::WaveFrame::kWaveformSize;
                    const int stride = juce::jmax (1, size / 32);
                    for (int i = 0; i < size; i += stride)
                        curve += "  " + juce::String (frame->time_domain[i], 4);
                }
            }

            moddrag::trace (curve);
        }

    private:
        //  The plot's background is the palette's own now (osui::kPlotBg): it is
        //  one step off kWidgetBg on purpose, because the plot sits *under* the
        //  panel and a panel edge has to read as an edge. A literal rather than
        //  `.darker()`, so what is on screen can be compared against a number.

        // ---- engine data ----------------------------------------------------
        struct Row
        {
            int group = 0;
            int component = 0;
            int type = 0;
            int keyframes = 0;
            bool isSource = false;
            juce::String name;
        };

        void readFrame (vital::Wavetable* table, int frame)
        {
            wave_.clear();

            const auto* data = table != nullptr ? table->getAllData() : nullptr;
            if (data == nullptr || frame < 0 || frame >= data->num_frames)
                return;

            const vital::mono_float* buffer = table->getBuffer (frame);
            if (buffer == nullptr)
                return;

            // Same discipline as WaveView: read on the message thread, and take
            // the engine's own rendered frame rather than re-rendering it - what
            // the oscillators play is what the picture has to show.
            wave_.assign (buffer, buffer + (size_t) vital::Wavetable::kWaveformSize);
        }

        // Thumbnails for the whole table, cached against the version. A 257
        // frame table is half a megabyte of floats, so re-reading it on every
        // poll would be work nobody sees; the version only moves when the table
        // is actually rebuilt.
        void rebuildFrameData (vital::Wavetable* table, int frames)
        {
            thumbs_.clear();

            if (table == nullptr || frames <= 0)
                return;

            constexpr int kSize = (int) vital::Wavetable::kWaveformSize;
            thumbs_.resize ((size_t) kGridCells);

            for (int cell = 0; cell < kGridCells; ++cell)
            {
                auto& points = thumbs_[(size_t) cell];
                points.fill (0.0f);

                const vital::mono_float* buffer = table->getBuffer (frameForCell (cell, frames));
                if (buffer == nullptr)
                    continue;

                float peak = 0.0f;
                for (int i = 0; i < kSize; ++i)
                    peak = juce::jmax (peak, std::abs (buffer[i]));

                // A silent frame is drawn flat rather than normalized up: a
                // thumbnail that amplified its own noise would show a shape the
                // table does not have.
                const float gain = peak > 1.0e-4f ? 1.0f / peak : 0.0f;

                for (int i = 0; i < kThumbPoints; ++i)
                {
                    const int index = juce::jlimit (0, kSize - 1,
                                                    i * kSize / (kThumbPoints - 1));
                    points[(size_t) i] = buffer[index] * gain;
                }
            }
        }

        // Which frame a grid cell shows. The grid is 80 cells wide and a table
        // can hold 257 frames, so a cell is a *sample* of the table rather than
        // a frame of its own; cell 0 and the last cell are pinned to the two
        // ends, so the first and the last frame are always on screen.
        static int frameForCell (int cell, int frames)
        {
            if (frames <= 1 || kGridCells <= 1)
                return 0;
            return juce::jlimit (0, frames - 1,
                                 (int) std::lround (cell * (frames - 1) / (double) (kGridCells - 1)));
        }

        static int cellForFrame (int frame, int frames)
        {
            if (frames <= 1 || kGridCells <= 1)
                return 0;
            return juce::jlimit (0, kGridCells - 1,
                                 (int) std::lround (frame * (kGridCells - 1) / (double) (frames - 1)));
        }

        void rebuildSpectra()
        {
            ampBars_.assign ((size_t) kNumBars, 0.0f);
            phaseBars_.assign ((size_t) kNumBars, 0.0f);

            if (wave_.empty())
                return;

            // Exactly the transform WaveFrame uses, and the way our own spectrum
            // view already runs it (Visualisers.h rebuildSpectrum): the real
            // frame in the low half, zeros in the high half, then vital's own
            // forward transform. Its output is interleaved re/im, so the bins
            // are read back as std::complex<float>.
            constexpr int kFrameSize = (int) vital::WaveFrame::kWaveformSize;
            constexpr int kFftFloats = 2 * kFrameSize;
            // The real transform fills kFrameSize/2 complex bins - DC up to
            // Nyquist-1 in vital's convention. WaveFrame's `frequency_domain`
            // array is one longer (kNumRealComplex) because it keeps the Nyquist
            // bin separately; there is nothing to read here for that extra slot,
            // so the aggregation runs over the 1024 the transform produces and
            // the panel's caption says 1024 for that reason.
            constexpr int kAnalysisBins = kFrameSize / 2;

            if ((int) fftBuffer_.size() < kFftFloats)
                fftBuffer_.assign ((size_t) kFftFloats, 0.0f);
            std::fill (fftBuffer_.begin(), fftBuffer_.end(), 0.0f);
            for (int i = 0; i < kFrameSize && i < (int) wave_.size(); ++i)
                fftBuffer_[(size_t) i] = wave_[(size_t) i];

            vital::FFT<vital::WaveFrame::kWaveformBits>::transform()
                ->transformRealForward (fftBuffer_.data());
            const auto* bins = reinterpret_cast<const std::complex<float>*> (fftBuffer_.data());

            static constexpr float kMinDb = -30.0f;
            static constexpr float kMaxDb = 50.0f;
            static constexpr float kDbRange = kMaxDb - kMinDb;
            static constexpr float kDbBoostPerOctave = 3.0f;
            constexpr float kBinScale = 1.0f / (float) kAnalysisBins;

            // Log frequency axis, the same one our spectrum view uses: bar i
            // owns the bins between exp2(i / bars * bits) and the next bar's
            // start, and keeps the loudest of them. Peak-hold rather than
            // average, because one strong harmonic falling between two bars
            // would otherwise disappear from the picture.
            for (int i = 0; i < kNumBars; ++i)
            {
                const double t0 = (double) i / kNumBars;
                const double t1 = (double) (i + 1) / kNumBars;
                const int from = juce::jlimit (0, kAnalysisBins - 1,
                                    (int) std::exp2 (t0 * (vital::WaveFrame::kWaveformBits - 1)));
                const int to = juce::jlimit (from, kAnalysisBins - 1,
                                    (int) std::exp2 (t1 * (vital::WaveFrame::kWaveformBits - 1)));

                float peakMag = 0.0f;
                float peakPhase = 0.0f;
                for (int b = from; b <= to; ++b)
                {
                    const float mag = std::abs (bins[b]);
                    if (mag >= peakMag)
                    {
                        peakMag = mag;
                        // The phase belongs to the bin the amplitude came from:
                        // reading it off a different bin would draw a phase
                        // spectrum that does not describe the amplitude one.
                        peakPhase = std::arg (bins[b]);
                    }
                }

                const float amp = peakMag * kBinScale;
                const float db = vital::utils::magnitudeToDb (juce::jmax (1.0e-9f, amp))
                                 + (float) t0 * (float) vital::WaveFrame::kWaveformBits
                                       * kDbBoostPerOctave;
                ampBars_[(size_t) i] = juce::jlimit (0.0f, 1.0f, (db - kMinDb) / kDbRange);
                phaseBars_[(size_t) i] = juce::jlimit (-1.0f, 1.0f,
                                                       peakPhase / juce::MathConstants<float>::pi);
            }
        }

        void rebuildRows()
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_);
            const int groups = creator != nullptr ? creator->numGroups() : 0;

            std::vector<Row> rows;
            std::vector<int> keyframes;

            for (int gi = 0; gi < groups; ++gi)
            {
                auto* group = creator->getGroup (gi);
                if (group == nullptr)
                    continue;

                const int components = group->numComponents();
                for (int ci = 0; ci < components; ++ci)
                {
                    auto* component = group->getComponent (ci);
                    if (component == nullptr)
                        continue;

                    Row row;
                    row.group = gi;
                    row.component = ci;
                    row.type = (int) component->getType();
                    row.keyframes = component->numFrames();
                    row.isSource = row.type < (int) WavetableComponentFactory::kNumSourceTypes;
                    row.name = juce::String (WavetableComponentFactory::getComponentName (
                                                component->getType()));
                    if (row.name.isEmpty())
                        row.name = "-";
                    rows.push_back (row);

                    // Keyframes are a property of a component, so the marks on
                    // the ruler are read from the components and not from the
                    // table. The union across the chain is what the structure
                    // actually is.
                    if (component->hasKeyframes())
                        for (int k = 0; k < component->numFrames(); ++k)
                            if (auto* keyframe = component->getFrameAt (k))
                                keyframes.push_back (keyframe->position());
                }
            }

            std::sort (keyframes.begin(), keyframes.end());
            keyframes.erase (std::unique (keyframes.begin(), keyframes.end()), keyframes.end());

            const bool changed = rows.size() != rows_.size();
            if (changed)
                rowsChanged_ = true;

            rows_ = std::move (rows);
            keyframeFrames_ = std::move (keyframes);

            // The selection is kept as a (group, component) pair rather than as
            // a row index: rows are rebuilt from the creator on every sync, and
            // a row index would drift the moment one is inserted.
            if (selIndex() < 0)
            {
                if (rows_.empty())
                {
                    selGroup_ = -1;
                    selComp_ = -1;
                }
                else
                {
                    selGroup_ = rows_.front().group;
                    selComp_ = rows_.front().component;
                }
            }

            selName_ = selected() != nullptr ? selected()->name : juce::String();
            updateDerivedGeometry();
        }

        int selIndex() const
        {
            for (int i = 0; i < (int) rows_.size(); ++i)
                if (rows_[(size_t) i].group == selGroup_ && rows_[(size_t) i].component == selComp_)
                    return i;
            return -1;
        }

        const Row* selected() const
        {
            const int index = selIndex();
            return index >= 0 ? &rows_[(size_t) index] : nullptr;
        }

        // Everything that depends on both the layout and the row list, worked
        // out in one place. It used to be computed inside paint(), which meant
        // the geometry a click used came from a different pass than the geometry
        // a paint drew - and a click that misses by one row is invisible.
        void updateDerivedGeometry()
        {
            visibleRows_ = juce::jlimit (0, juce::jmax (0, (listR_.getHeight() - 8) / kRowH),
                                         (int) rows_.size());

            addR_ = {};
            addGroup_ = -1;
            if (onAddComponent != nullptr && ! rows_.empty())
            {
                const int y = listR_.getY() + 4 + visibleRows_ * kRowH;
                if (y + 20 <= listR_.getBottom() - 2)
                {
                    addR_ = { listR_.getX() + 2, y, listR_.getWidth() - 4, 20 };
                    addGroup_ = rows_.back().group;
                }
            }
        }

        // ---- writes ---------------------------------------------------------
        void writeFrame (int frame)
        {
            if (frames_ <= 0)
                return;

            const int value = juce::jlimit (0, frames_ - 1, frame);
            frame_ = value;
            shownFrame_ = -1;   // force the picture to follow on the next sync
            // The one write this page makes, through the same path the
            // oscillator's own picture uses to scrub. Nothing here holds engine
            // state of its own, so the write does not have to be mirrored into a
            // member to be seen - the next sync reads it back.
            proc_.setControlValue (frameParam_, (vital::mono_float) value);
            repaint();
        }

        void applySlider (int y)
        {
            if (frames_ <= 1)
                return;

            const float top = (float) sliderR_.getY();
            const float height = (float) juce::jmax (1, sliderR_.getHeight());
            const float t = juce::jlimit (0.0f, 1.0f, ((float) y - top) / height);
            // Down the track is *up* the frame axis: the slider's bottom is
            // frame 0, so a drag up the screen walks forward through the table.
            writeFrame (juce::roundToInt ((1.0f - t) * (float) (frames_ - 1)));
        }

        void applyCell (int cell)
        {
            writeFrame (frameForCell (cell, juce::jmax (1, frames_)));
        }

        void selectRow (int row)
        {
            if (row < 0 || row >= (int) rows_.size())
                return;

            selGroup_ = rows_[(size_t) row].group;
            selComp_ = rows_[(size_t) row].component;
            selName_ = rows_[(size_t) row].name;
            published_.clear();
            repaint();
        }

        // ---- hit testing ----------------------------------------------------
        int rowAt (juce::Point<int> p) const
        {
            for (int i = 0; i < visibleRows_; ++i)
                if (rowRect (i).contains (p))
                    return i;
            return -1;
        }

        int cellAt (juce::Point<int> p) const
        {
            for (int c = 0; c < kGridCells; ++c)
                if (cellRect (c).contains (p))
                    return c;
            return -1;
        }

        // The frame header's segmented controls: the page's own view state -
        // what the amplitude spectrum is measured in, and how hard the waveform
        // is magnified. Returns an index into `segmentRects_`, or -1.
        int segmentedAt (juce::Point<int> p) const
        {
            for (int i = 0; i < (int) segmentRects_.size(); ++i)
                if (segmentRects_[(size_t) i].second.contains (p))
                    return i;
            return -1;
        }

        void applySegment (int seg)
        {
            if (seg < 0 || seg >= (int) segmentRects_.size())
                return;

            switch (segmentRects_[(size_t) seg].first)
            {
                case kSegPower:  ampPowerScale_ = true;  break;
                case kSegLinear: ampPowerScale_ = false; break;
                case kSegZoom1:  zoom_ = 1;  break;
                case kSegZoom4:  zoom_ = 4;  break;
                case kSegZoom16: zoom_ = 16; break;
                default: return;
            }

            hoverSeg_ = -1;
            repaint();
        }

        enum Segment { kSegPower = 0, kSegLinear, kSegZoom1, kSegZoom4, kSegZoom16 };

        juce::Rectangle<int> rowRect (int index) const
        {
            return { listR_.getX() + 2, listR_.getY() + 4 + index * kRowH,
                     listR_.getWidth() - 4, kRowH - 2 };
        }

        juce::Rectangle<int> cellRect (int index) const
        {
            const auto inner = gridR_.reduced (20, 11);
            const int col = index % kGridCols;
            const int row = index / kGridCols;
            const float cw = (inner.getWidth() - (kGridCols - 1) * kCellGap) / (float) kGridCols;
            const float ch = (inner.getHeight() - (kGridRows - 1) * kCellGap) / (float) kGridRows;
            return { inner.getX() + (int) std::lround (col * (cw + kCellGap)),
                     inner.getY() + (int) std::lround (row * (ch + kCellGap)),
                     (int) std::lround (cw), (int) std::lround (ch) };
        }

        // ---- painting: the bar across the top -------------------------------
        void paintTitleBar (juce::Graphics& g)
        {
            g.setColour (kHeadingBg);
            g.fillRect (titleR_);
            g.setColour (kBody.withAlpha (0.6f));
            g.fillRect (titleR_.getX(), titleR_.getBottom() - 1, titleR_.getWidth(), 1);

            const auto badge = juce::Rectangle<int> (titleR_.getX() + 14, titleR_.getY() + 11, 44, 22);
            g.setColour (kAccentOsc.base.withAlpha (0.18f));
            g.fillRoundedRectangle (badge.toFloat(), 11.0f);
            g.setColour (kAccentOsc.base);
            g.drawRoundedRectangle (badge.toFloat().reduced (0.5f), 11.0f, 1.0f);
            g.setFont (osui::valueFont (10.5f));
            g.drawText ("OSC " + juce::String (osc_ + 1), badge, juce::Justification::centred, false);

            g.setFont (osui::labelFont (9.5f));
            g.setColour (kOffText);
            g.drawText ("WAVETABLE", badge.getRight() + 8, titleR_.getY(), 120, titleR_.getHeight(),
                        juce::Justification::centredLeft, false);

            // The name is read-only here. The oscillator page's own picture
            // already carries the name menu that loads and renames, and a second
            // control for the same job on the page you open *from* that picture
            // would be a copy rather than a control.
            g.setColour (kWidgetBg);
            g.fillRoundedRectangle (pillR_.toFloat(), 13.0f);
            g.setColour (kBody);
            g.drawRoundedRectangle (pillR_.toFloat().reduced (0.5f), 13.0f, 1.0f);
            g.setFont (osui::valueFont (12.0f));
            g.setColour (tableName_.isEmpty() ? kOffText : kHeadingText);
            g.drawText (tableName_.isEmpty() ? juce::String ("NO TABLE") : tableName_,
                        pillR_.reduced (14, 0), juce::Justification::centred, true);

            // The way out. Hand drawn, and it exists because the page it
            // replaces could not have one: there the GL context painted with
            // component painting switched off, so a JUCE child was covered by
            // the section's own output.
            const auto close = closeR_.toFloat().reduced (0.5f);
            g.setColour (hoverClose_ ? kDanger.withAlpha (0.20f) : kWidgetBg);
            g.fillRoundedRectangle (close, 3.0f);
            g.setColour (hoverClose_ ? kDanger : kBody);
            g.drawRoundedRectangle (close, 3.0f, 1.0f);

            // Drawn rather than set as U+2715: the glyph's own weight does not
            // match the panel's 1px furniture, and a mark is the one place in
            // this page where the ink is the whole message.
            const auto c = close.getCentre();
            constexpr float kArm = 5.0f;
            juce::Path cross;
            cross.startNewSubPath (c.x - kArm, c.y - kArm);
            cross.lineTo (c.x + kArm, c.y + kArm);
            cross.startNewSubPath (c.x + kArm, c.y - kArm);
            cross.lineTo (c.x - kArm, c.y + kArm);
            g.setColour (hoverClose_ ? kDanger : kOffText);
            g.strokePath (cross, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
        }

        // ---- painting: the frame header -------------------------------------
        void paintFrameHeader (juce::Graphics& g)
        {
            g.setColour (kWidgetBg);
            g.fillRect (headerR_);

            g.setFont (osui::labelFont (9.5f));
            g.setColour (kOffText);
            g.drawText ("FRAME", headerR_.getX() + 10, headerR_.getY(), 46, headerR_.getHeight(),
                        juce::Justification::centredLeft, false);

            g.setFont (osui::valueFont (12.5f));
            g.setColour (kHeadingText);
            g.drawText (frames_ > 0 ? juce::String (frame_ + 1) : juce::String ("-"),
                        headerR_.getX() + 54, headerR_.getY(), 42, headerR_.getHeight(),
                        juce::Justification::centredRight, false);

            g.setFont (osui::labelFont (10.0f));
            g.setColour (kOffText);
            g.drawText ("/ " + juce::String (frames_),
                        headerR_.getX() + 100, headerR_.getY(), 60, headerR_.getHeight(),
                        juce::Justification::centredLeft, false);

            // Position, drawn as a bar rather than as a second number: the
            // number is already there, and the bar is the part that still reads
            // while a modulator moves it.
            const auto track = juce::Rectangle<int> (headerR_.getX() + 176,
                                                     headerR_.getCentreY() - 2, 100, 4);
            g.setColour (kTextBg);
            g.fillRoundedRectangle (track.toFloat(), 2.0f);
            if (frames_ > 1)
            {
                const float t = (float) frame_ / (float) (frames_ - 1);
                g.setColour (kAccentOsc.base);
                g.fillRoundedRectangle (track.toFloat()
                                            .withWidth (juce::jmax (3.0f, track.getWidth() * t)),
                                        2.0f);
            }

            // ---- the segmented controls ---------------------------------------
            //  Built and remembered in one pass, and that list is what the hit
            //  test walks - one description of the row, so a segment cannot be
            //  drawn in one place and clickable in another.
            segmentRects_.clear();

            const int segY = headerR_.getY() + 4;
            constexpr int kSegH = 15;
            int cursor = headerR_.getRight() - 30;

            auto push = [&] (int id, int width, const juce::String& label)
            {
                const juce::Rectangle<int> rect { cursor - width, segY, width, kSegH };
                cursor = rect.getX() - 4;
                segmentRects_.emplace_back (id, rect);
                drawSegment (g, rect, label, segmentOn (id));
            };

            push (kSegZoom16, 30, "16x");
            push (kSegZoom4, 30, "4x");
            push (kSegZoom1, 30, "1x");
            cursor -= 4;
            push (kSegLinear, 54, "LINEAR");
            push (kSegPower, 54, "POWER");
        }

        bool segmentOn (int id) const
        {
            switch (id)
            {
                case kSegPower:  return ampPowerScale_;
                case kSegLinear: return ! ampPowerScale_;
                case kSegZoom1:  return zoom_ == 1;
                case kSegZoom4:  return zoom_ == 4;
                case kSegZoom16: return zoom_ == 16;
                default: return false;
            }
        }

        void drawSegment (juce::Graphics& g, juce::Rectangle<int> rect,
                          const juce::String& label, bool on) const
        {
            const bool hot = (hoverSeg_ >= 0 && hoverSeg_ < (int) segmentRects_.size()
                              && segmentRects_[(size_t) hoverSeg_].second == rect);

            g.setColour (on ? kAccentOsc.base.withAlpha (0.22f)
                            : kWidgetBg.brighter (hot ? 0.14f : 0.0f));
            g.fillRoundedRectangle (rect.toFloat(), 2.0f);
            g.setColour (on ? kAccentOsc.base.withAlpha (0.85f) : kBody);
            g.drawRoundedRectangle (rect.toFloat().reduced (0.5f), 2.0f, 0.8f);
            g.setFont (osui::labelFont (9.0f));
            g.setColour (on ? kAccentOsc.base : kOffText);
            g.drawText (label, rect, juce::Justification::centred, false);
        }

        // ---- painting: the waveform ----------------------------------------
        void paintWaveform (juce::Graphics& g)
        {
            const auto area = plotR_.toFloat();
            g.setColour (osui::kPlotBg);
            g.fillRoundedRectangle (area, 3.0f);

            // Grid: eighths across, plus the zero line. Thin enough to sit under
            // the trace rather than beside it.
            g.setColour (kBody.withAlpha (0.20f));
            for (int i = 1; i < 8; ++i)
                g.drawVerticalLine ((int) (area.getX() + area.getWidth() * i / 8.0f),
                                    area.getY() + 1.0f, area.getBottom() - 1.0f);
            g.setColour (kBody.withAlpha (0.55f));
            g.drawHorizontalLine ((int) area.getCentreY(), area.getX() + 1.0f, area.getRight() - 1.0f);

            if (wave_.empty())
            {
                g.setFont (osui::labelFont (11.0f));
                g.setColour (kOffText);
                g.drawText ("NO WAVETABLE", plotR_, juce::Justification::centred, false);
            }
            else
            {
                // An envelope, not a polyline through every sample: 2048 samples
                // on ~988 px is four samples per column, and joining them draws
                // a shape that depends on where the samples happened to land.
                // Each column keeps the min and the max of the samples under it,
                // which is what a waveform is supposed to show.
                const int columns = juce::jmax (1, (int) area.getWidth());
                const int count = (int) wave_.size();
                const float half = area.getHeight() * 0.5f;
                const float gain = (float) zoom_;

                std::vector<float> top ((size_t) columns), bottom ((size_t) columns);
                for (int x = 0; x < columns; ++x)
                {
                    const int from = (int) ((int64_t) x * count / columns);
                    const int to = juce::jmax (from + 1, (int) ((int64_t) (x + 1) * count / columns));
                    float lo = 1.0e9f, hi = -1.0e9f;
                    for (int i = from; i < to && i < count; ++i)
                    {
                        lo = juce::jmin (lo, wave_[(size_t) i]);
                        hi = juce::jmax (hi, wave_[(size_t) i]);
                    }
                    top[(size_t) x] = juce::jlimit (-1.0f, 1.0f, hi * gain);
                    bottom[(size_t) x] = juce::jlimit (-1.0f, 1.0f, lo * gain);
                }

                juce::Path shape;
                shape.startNewSubPath (area.getX(), area.getCentreY() - top[0] * half);
                for (int x = 1; x < columns; ++x)
                    shape.lineTo (area.getX() + (float) x, area.getCentreY() - top[(size_t) x] * half);
                for (int x = columns - 1; x >= 0; --x)
                    shape.lineTo (area.getX() + (float) x, area.getCentreY() - bottom[(size_t) x] * half);
                shape.closeSubPath();

                g.saveState();
                g.reduceClipRegion (area.toNearestInt().reduced (1));
                juce::ColourGradient fill (kAccentOsc.base.withAlpha (0.30f),
                                           area.getCentreX(), area.getY(),
                                           kAccentOsc.tip.withAlpha (0.10f),
                                           area.getCentreX(), area.getBottom(), false);
                g.setGradientFill (fill);
                g.fillPath (shape);
                g.setColour (kAccentOsc.base);
                g.strokePath (shape, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
                g.restoreState();
            }

            // ---- the frame slider --------------------------------------------
            //  Vertical, down the left edge, because the frame axis is this
            //  picture's second dimension: the horizontal axis is the waveform's
            //  phase, and the two must not be the same axis.
            const auto track = sliderR_.toFloat();
            g.setColour (kTextBg);
            g.fillRoundedRectangle (track, 7.0f);
            g.setColour (kBody.withAlpha (0.8f));
            g.drawRoundedRectangle (track.reduced (0.5f), 7.0f, 0.8f);

            if (frames_ > 1)
            {
                const float t = (float) frame_ / (float) (frames_ - 1);
                const float cy = track.getBottom() - t * track.getHeight();

                g.setColour (kAccentOsc.base.withAlpha (0.45f));
                g.fillRoundedRectangle (track.withTop (juce::roundToInt (cy)), 7.0f);

                const auto handle = juce::Rectangle<float> (track.getX() - 3.0f, cy - 4.5f,
                                                            track.getWidth() + 6.0f, 9.0f);
                g.setColour (kAccentOsc.base);
                g.fillRoundedRectangle (handle, 4.0f);
                g.setColour (juce::Colours::white.withAlpha (0.85f));
                g.drawRoundedRectangle (handle.reduced (0.5f), 4.0f, 1.0f);
            }

            // Ticks beside the track, so the slider reads as a scale with a
            // travel rather than as a bar that happens to be green.
            g.setColour (kBody.withAlpha (0.75f));
            for (int i = 0; i <= 8; ++i)
            {
                const float y = track.getY() + track.getHeight() * i / 8.0f;
                const float len = (i % 4 == 0) ? 6.0f : 3.0f;
                g.drawLine (track.getRight() + 1.0f, y, track.getRight() + 1.0f + len, y, 1.0f);
            }

            // ---- canvas or picture? ------------------------------------------
            //  An outline and a label, drawn only when a drag in here would
            //  actually store something. The alternative - a plot that looks the
            //  same either way - is how a page teaches people that dragging does
            //  nothing, which is the defect this whole rewrite exists to undo.
            if (editKeyframe() != nullptr)
            {
                g.setColour (kAccentOsc.base.withAlpha (0.75f));
                g.drawRoundedRectangle (area.reduced (0.5f), 3.0f, 1.0f);

                g.setFont (osui::labelFont (9.0f));
                g.setColour (kAccentOsc.base.withAlpha (0.9f));
                g.drawText ("DRAG TO DRAW", plotR_.reduced (7, 5),
                            juce::Justification::bottomRight, false);
            }
        }

        // ---- painting: the selected component -------------------------------
        void paintContextBar (juce::Graphics& g)
        {
            g.setColour (kPageBg);
            g.fillRect (contextR_);
            g.setColour (kBody.withAlpha (0.35f));
            g.fillRect (contextR_.getX(), contextR_.getY(), contextR_.getWidth(), 1);

            const Row* row = selected();
            if (row == nullptr)
            {
                g.setFont (osui::labelFont (10.0f));
                g.setColour (kOffText);
                g.drawText ("SELECT A COMPONENT FROM THE LIST BELOW",
                            contextR_.reduced (20, 0), juce::Justification::centredLeft, false);
                return;
            }

            const auto accent = row->isSource ? kAccentOsc.base : kAccentOsc.tip;

            g.setColour (accent);
            g.fillRoundedRectangle (juce::Rectangle<float> ((float) contextR_.getX() + 20.0f,
                                                            (float) contextR_.getY() + 12.0f,
                                                            8.0f, 8.0f), 1.0f);

            g.setFont (osui::valueFont (10.0f));
            g.setColour (accent);
            g.drawText (row->name, contextR_.getX() + 34, contextR_.getY() + 6, 420, 18,
                        juce::Justification::centredLeft, false);

            // One line of facts, each read from the component itself: its
            // classification, its place in the chain, how many keyframes it owns
            // and how it interpolates between them. Nothing here is a control,
            // and that is deliberate - a component's parameters live in the
            // component rather than in the engine's parameter table, and wiring
            // those is stage two.
            juce::StringArray facts;
            facts.add (row->isSource ? juce::String ("SOURCE")
                                     : "MODIFIER " + juce::String (row->component));
            facts.add ("CHAIN " + juce::String (row->component + 1) + " OF "
                       + juce::String (rowsInGroup (row->group)));
            facts.add (juce::String (row->keyframes) + " KEYFRAME"
                       + (row->keyframes == 1 ? "" : "S"));
            if (auto* component = componentFor (*row); component != nullptr)
                facts.add (interpolationName (component->getInterpolationStyle()));

            g.setFont (osui::labelFont (9.5f));
            g.setColour (kOffText);
            g.drawText (facts.joinIntoString ("   \u00b7   "),
                        contextR_.getX() + 34, contextR_.getY() + 26, 700, 16,
                        juce::Justification::centredLeft, false);

            // The right end reports this component's actual status rather than a
            // fixed caption, which would be a lie one way or the other: a Wave
            // Source has a canvas and says which keyframe it is drawing, and
            // anything else says why the plot will not take a drag.
            g.setFont (osui::labelFont (9.0f));

            if (auto* keyframe = editKeyframe(); keyframe != nullptr)
            {
                auto* source = selectedWaveSource();
                const int total = source != nullptr ? juce::jmax (1, source->numFrames()) : 1;
                const int shown = editKeyframeIndex();

                g.setColour (kAccentOsc.base.withAlpha (0.9f));
                g.drawText ("DRAWING KEYFRAME " + juce::String (shown + 1)
                                + " OF " + juce::String (total)
                                + "  \u00b7  DRAG THE WAVEFORM, RIGHT-CLICK FOR MORE",
                            contextR_.reduced (20, 0), juce::Justification::centredRight, false);
            }
            else
            {
                g.setColour (kOffText.withAlpha (0.7f));
                g.drawText (row->isSource
                                ? "READ-ONLY - THIS SOURCE TYPE HAS NO CANVAS YET"
                                : "READ-ONLY - COMPONENT CONTROLS LAND NEXT",
                            contextR_.reduced (20, 0), juce::Justification::centredRight, false);
            }
        }

        int rowsInGroup (int group) const
        {
            int n = 0;
            for (const auto& row : rows_)
                if (row.group == group)
                    ++n;
            return n;
        }

        WavetableComponent* componentFor (const Row& row) const
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_);
            auto* group = creator != nullptr ? creator->getGroup (row.group) : nullptr;
            return group != nullptr ? group->getComponent (row.component) : nullptr;
        }

        // ---- the edit target ------------------------------------------------
        //  Which component, if any, the plot can draw into. It is tied to the
        //  selection because the two things being matched are "what the picture
        //  shows" and "what a drag would write" - and a drag that wrote into a
        //  component other than the one named in the context bar would be a
        //  picture of something else.
        WaveSource* selectedWaveSource() const
        {
            const Row* row = selected();
            if (row == nullptr || ! row->isSource)
                return nullptr;

            auto* component = componentFor (*row);
            if (component == nullptr
                || component->getType() != WavetableComponentFactory::kWaveSource)
                return nullptr;

            return static_cast<WaveSource*> (component);
        }

        // Which keyframe of the selected source the plot edits, or -1 for none.
        //
        // A single-keyframe source - what a fresh patch has - has only one
        // answer. One with several is edited at whichever keyframe sits nearest
        // to the frame the oscillator is actually reading, because that is the
        // frame whose picture is on screen: writing into a keyframe four frames
        // away would change a waveform nobody is looking at, and doing it
        // silently is worse than not doing it. Ties go to the lower position, so
        // the choice does not flicker while the frame sweeps past a midpoint.
        //
        // The keyframe layer proper - selecting, moving, adding, removing
        // keyframes - is a separate stage of its own. This only decides which
        // one a drag is allowed to reach.
        int editKeyframeIndex() const
        {
            auto* source = selectedWaveSource();
            if (source == nullptr)
                return -1;

            const int count = source->numFrames();
            if (count <= 0)
                return -1;

            if (count == 1)
                return 0;

            int best = -1;
            int bestDistance = 0;

            for (int i = 0; i < count; ++i)
            {
                auto* keyframe = source->getKeyframe (i);
                if (keyframe == nullptr)
                    continue;

                const int delta = keyframe->position() - frame_;
                const int distance = delta < 0 ? -delta : delta;

                if (best < 0 || distance < bestDistance)
                {
                    best = i;
                    bestDistance = distance;
                }
            }

            return best;
        }

        // The keyframe the plot edits. Kept separate from the index because the
        // context bar and the trace both have to name *which* one a drag would
        // land on - a page that says "1 OF 3" while writing into the third is
        // the kind of quiet mismatch this whole rewrite exists to undo.
        WaveSourceKeyframe* editKeyframe() const
        {
            auto* source = selectedWaveSource();
            const int index = editKeyframeIndex();

            return (source != nullptr && index >= 0) ? source->getKeyframe (index) : nullptr;
        }

        // x -> sample index. The frame is 2048 samples across ~988 px, so a
        // column covers about two of them; this is the sample under the pointer,
        // because the write is per sample and not per drawn pixel.
        int waveIndexAt (int x) const
        {
            const float w = juce::jmax (1.0f, (float) plotR_.getWidth());
            const float t = juce::jlimit (0.0f, 1.0f, ((float) x - (float) plotR_.getX()) / w);
            const int last = vital::WaveFrame::kWaveformSize - 1;
            return juce::jlimit (0, last, juce::roundToInt (t * (float) last));
        }

        // y -> sample value: the mapping the picture is drawn with, inverted -
        // including the zoom. At 4x the top of the plot is a quarter of full
        // scale, so a drag up there has to mean a quarter rather than a clip.
        float waveValueAt (int y) const
        {
            const float half = juce::jmax (1.0f, plotR_.getHeight() * 0.5f);
            const float v = ((float) plotR_.getCentreY() - (float) y) / half;
            return juce::jlimit (-1.0f, 1.0f, v / juce::jmax (0.01f, (float) zoom_));
        }

        // Writes one span of samples and puts the result into the engine.
        //
        // The samples between the two ends are filled by slope rather than by
        // the pointer's own path, so a drag that skips a hundred samples in one
        // event still lands a straight segment. Vital's editor fills the same
        // way (wave_source_editor.cpp's changeValues).
        void paintTo (int from, int to, float fromValue, float toValue)
        {
            auto* keyframe = editKeyframe();
            if (keyframe == nullptr)
                return;

            auto* frame = keyframe->wave_frame();
            if (frame == nullptr)
                return;

            const int size = vital::WaveFrame::kWaveformSize;
            const int ia = juce::jlimit (0, size - 1, from);
            const int ib = juce::jlimit (0, size - 1, to);
            const int lo = juce::jmin (ia, ib);
            const int hi = juce::jmax (ia, ib);

            const float vLo = (lo == ia) ? fromValue : toValue;
            const float vHi = (hi == ia) ? fromValue : toValue;

            // Published so a probe can tell "the drag never arrived" apart from
            // "the drag arrived and wrote almost nothing" - two failures that
            // look identical from the curve alone.
            moddrag::trace ("wtpaint  " + juce::String (lo) + " .. " + juce::String (hi)
                            + "  v " + juce::String (vLo, 4) + " -> " + juce::String (vHi, 4));

            for (int i = lo; i <= hi; ++i)
            {
                const float t = (hi > lo) ? (float) (i - lo) / (float) (hi - lo) : 0.0f;
                frame->time_domain[i] = vLo + (vHi - vLo) * t;
            }

            // The keyframe keeps its own spectrum and the renderer interpolates
            // in the frequency domain, so the transform is part of the write and
            // not a later step.
            frame->toFrequencyDomain();

            // One frame, not the whole table: this runs on every drag event, and
            // the full render is what the release pays for. That split is
            // Vital's (wavetable_edit_section.cpp:469-478).
            if (auto* creator = proc_.engine().getWavetableCreator (osc_); creator != nullptr)
                creator->render (juce::jmax (0, shownFrame_ >= 0 ? shownFrame_ : frame_));

            repaint();
        }

        void showWaveMenu()
        {
            juce::PopupMenu menu;
            menu.addItem (1, "Clear");
            menu.addItem (2, "Flip vertical");
            menu.addItem (3, "Flip horizontal");
            menu.addSeparator();
            menu.addItem (4, "What can be drawn here");

            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                                [this] (int result)
                                {
                                    if (result == 0)
                                        return;

                                    if (result == 4)
                                    {
                                        juce::AlertWindow::showMessageBoxAsync (
                                            juce::MessageBoxIconType::InfoIcon,
                                            "Wave source canvas",
                                            "Drag to draw this Wave Source's waveform; the samples "
                                            "between two drag events are filled in, so the curve "
                                            "follows the path your hand took.\n\n"
                                            "Only a Wave Source can be drawn on - its waveform is "
                                            "the one thing in the chain this page can store. "
                                            "Select any other component and the plot goes back to "
                                            "being a picture of what the oscillators play.");
                                        return;
                                    }

                                    applyWaveCommand (result);
                                });
        }

        // The three commands Vital's own editor offers on this canvas
        // (wave_source_editor.cpp's clear() / flipVertical() / flipHorizontal()),
        // with the same meaning - including Clear, which is a flat line at zero
        // rather than silence: the table re-normalises on render.
        void applyWaveCommand (int command)
        {
            auto* keyframe = editKeyframe();
            if (keyframe == nullptr)
                return;

            auto* frame = keyframe->wave_frame();
            if (frame == nullptr)
                return;

            const int size = vital::WaveFrame::kWaveformSize;

            if (command == 1)
            {
                for (int i = 0; i < size; ++i)
                    frame->time_domain[i] = 0.0f;
            }
            else if (command == 2)
            {
                for (int i = 0; i < size; ++i)
                    frame->time_domain[i] = -frame->time_domain[i];
            }
            else if (command == 3)
            {
                for (int i = 0; i < size / 2; ++i)
                {
                    const float other = frame->time_domain[size - 1 - i];
                    frame->time_domain[size - 1 - i] = frame->time_domain[i];
                    frame->time_domain[i] = other;
                }
            }
            else
            {
                return;
            }

            frame->toFrequencyDomain();

            if (auto* creator = proc_.engine().getWavetableCreator (osc_); creator != nullptr)
                creator->render();

            shownFrame_ = -1;
            published_.clear();
            repaint();
        }

        static juce::String interpolationName (int style)
        {
            switch (style)
            {
                case WavetableComponent::kNone:  return "HOLD";
                case WavetableComponent::kCubic: return "CUBIC";
                default:                         return "LINEAR";
            }
        }

        // ---- painting: the two spectra ---------------------------------------
        void paintSpectrum (juce::Graphics& g, juce::Rectangle<int> panel, bool phase)
        {
            const auto area = panel.toFloat();
            g.setColour (kWidgetBg);
            g.fillRoundedRectangle (area, 3.0f);
            g.setColour (kBody);
            g.drawRoundedRectangle (area.reduced (0.5f), 3.0f, 1.0f);

            g.setFont (osui::labelFont (9.0f));
            g.setColour (kOffText);
            g.drawText (phase ? "PHASE" : "AMPLITUDE",
                        panel.getX() + 10, panel.getY(), 160, 16,
                        juce::Justification::centredLeft, false);

            // The caption says what was aggregated, because the ratio is the
            // whole reason this picture is readable: 1024 bins on 64 bars is the
            // fix, and a reader who cannot see the ratio cannot tell whether the
            // picture is honest.
            g.setColour (kOffText.withAlpha (0.8f));
            g.drawText (juce::String ((int) vital::WaveFrame::kWaveformSize / 2) + " BINS \u2192 "
                        + juce::String (kNumBars) + " BARS"
                        + (phase ? juce::String()
                                 : juce::String (ampPowerScale_ ? "  POWER" : "  LINEAR")),
                        panel.getX(), panel.getY(), panel.getWidth() - 10, 16,
                        juce::Justification::centredRight, false);

            const auto& bars = phase ? phaseBars_ : ampBars_;
            if (bars.empty())
                return;

            const float x0 = area.getX() + 10.0f;
            const float x1 = area.getRight() - 10.0f;
            const float slot = (x1 - x0) / (float) kNumBars;
            constexpr float kGap = 4.6f;
            const float barW = juce::jmax (1.5f, slot - kGap);

            if (phase)
            {
                const float cy = area.getCentreY() + 4.0f;
                g.setColour (kBody.withAlpha (0.6f));
                g.drawLine (x0, cy, x1, cy, 1.0f);

                for (int i = 0; i < kNumBars; ++i)
                {
                    const float v = bars[(size_t) i];
                    const float h = std::abs (v) * 26.0f;
                    if (h < 1.0f)
                        continue;
                    const float x = x0 + i * slot + kGap * 0.5f;
                    // Which side of the line a bar sits on is the phase's sign,
                    // so the two directions get two colours as well as two
                    // directions: colour alone would be unreadable at 11px wide,
                    // and direction alone would be unreadable at 1px tall.
                    g.setColour ((v > 0.0f ? kAccentOsc.tip : kAccentOsc.tip.darker (0.35f))
                                     .withAlpha (0.62f));
                    g.fillRoundedRectangle (v > 0.0f ? juce::Rectangle<float> (x, cy, barW, h)
                                                     : juce::Rectangle<float> (x, cy - h, barW, h),
                                            1.0f);
                }
                return;
            }

            const float base = area.getBottom() - 8.0f;
            g.setColour (kBody.withAlpha (0.5f));
            g.drawLine (x0, base, x1, base, 1.0f);

            for (int i = 0; i < kNumBars; ++i)
            {
                // Power scale is the square root, which is what Vital's Power
                // Scale switch does to this same picture: it lifts the quiet end
                // so a small harmonic is not a one-pixel stub.
                const float v = ampPowerScale_ ? std::sqrt (bars[(size_t) i]) : bars[(size_t) i];
                const float h = v * 40.0f;
                if (h < 1.0f)
                    continue;
                g.setColour (kAccentOsc.base.withAlpha (0.82f));
                g.fillRoundedRectangle (x0 + i * slot + kGap * 0.5f, base - h, barW, h, 1.0f);
            }
        }

        // ---- painting: the frame axis, top half -----------------------------
        void paintRuler (juce::Graphics& g)
        {
            g.setColour (kPageBg);
            g.fillRect (rulerR_);
            g.setColour (kBody.withAlpha (0.35f));
            g.fillRect (rulerR_.getX(), rulerR_.getY(), rulerR_.getWidth(), 1);

            g.setFont (osui::labelFont (9.0f));
            g.setColour (kOffText);
            g.drawText ("COMPONENTS", rulerR_.getX() + 10, rulerR_.getY(), 80, rulerR_.getHeight(),
                        juce::Justification::centredLeft, false);
            g.setColour (kHeadingText);
            g.drawText (juce::String ((int) rows_.size()),
                        rulerR_.getX() + 92, rulerR_.getY(), 30, rulerR_.getHeight(),
                        juce::Justification::centredLeft, false);
            g.setColour (kOffText);
            g.drawText (juce::String ((int) keyframeFrames_.size()) + " KEYFRAMES",
                        rulerR_.getX() + 120, rulerR_.getY(), 130, rulerR_.getHeight(),
                        juce::Justification::centredRight, false);

            if (frames_ <= 1)
                return;

            // The frame axis, drawn once and shared with the grid below it: the
            // ticks are the grid's column rules, so a mark on the ruler and the
            // cell under it are the same frame by construction.
            const float y1 = (float) rulerR_.getBottom();
            for (int col = 0; col <= kGridCols; ++col)
            {
                const auto cell = cellRect (juce::jmin (kGridCells - 1, col * kGridRows));
                const float x = (col == kGridCols) ? (float) cell.getRight() + 1.0f
                                                   : (float) cell.getX();
                const bool tall = (col % 4 == 0);
                g.setColour (kBody.withAlpha (tall ? 0.55f : 0.30f));
                g.drawLine (x, y1 - (tall ? 8.0f : 5.0f), x, y1, 1.0f);
            }

            for (int frame : keyframeFrames_)
            {
                const auto cell = cellRect (cellForFrame (frame, frames_));
                const float x = (float) cell.getCentreX();
                g.setColour (kAccentOsc.tip);
                g.fillRoundedRectangle (juce::Rectangle<float> (x - 3.5f,
                                                                (float) rulerR_.getY() + 4.0f,
                                                                7.0f, 7.0f), 1.0f);
                g.setColour (kAccentOsc.tip.withAlpha (0.45f));
                g.drawLine (x, (float) rulerR_.getY() + 11.0f, x, y1, 1.0f);
            }

            const auto here = cellRect (cellForFrame (frame_, frames_));
            const float x = (float) here.getCentreX();
            g.setColour (kAccentOsc.base);
            g.drawLine (x, (float) rulerR_.getY() + 2.0f, x, y1, 1.6f);

            juce::Path head;
            head.startNewSubPath (x - 5.0f, (float) rulerR_.getY() + 2.0f);
            head.lineTo (x + 5.0f, (float) rulerR_.getY() + 2.0f);
            head.lineTo (x, (float) rulerR_.getY() + 10.0f);
            head.closeSubPath();
            g.fillPath (head);
        }

        // ---- painting: the component list and the frame grid ----------------
        void paintTimeline (juce::Graphics& g)
        {
            // ---- the component list -------------------------------------------
            g.setColour (kWidgetBg);
            g.fillRoundedRectangle (listR_.toFloat(), 3.0f);
            g.setColour (kBody);
            g.drawRoundedRectangle (listR_.toFloat().reduced (0.5f), 3.0f, 1.0f);

            if (rows_.empty())
            {
                g.setFont (osui::labelFont (10.0f));
                g.setColour (kOffText);
                g.drawText ("NO COMPONENTS", listR_, juce::Justification::centred, false);
            }

            for (int i = 0; i < visibleRows_; ++i)
            {
                const auto row = rows_[(size_t) i];
                const auto rect = rowRect (i);
                const bool isSelected = (row.group == selGroup_ && row.component == selComp_);
                const bool hot = (hoverRow_ == i);
                const auto accent = row.isSource ? kAccentOsc.base : kAccentOsc.tip;

                if (isSelected)
                {
                    g.setColour (accent.withAlpha (0.16f));
                    g.fillRoundedRectangle (rect.toFloat(), 2.0f);
                    g.setColour (accent);
                    g.fillRect (rect.getX(), rect.getY() + 3, 2, rect.getHeight() - 6);
                }
                else if (hot)
                {
                    g.setColour (kBody.withAlpha (0.22f));
                    g.fillRoundedRectangle (rect.toFloat(), 2.0f);
                }

                // A dot per row, and it means exactly one thing: a source or a
                // modifier. There is no per-component enable in the model - the
                // "power" in Vital's section menu is Power *Scale*, the
                // amplitude axis switch that lives in this page's frame header -
                // so a switch drawn here would be a control with nothing behind
                // it, which is the defect this page exists to remove.
                g.setColour (accent);
                g.fillEllipse ((float) rect.getX() + 10.0f, (float) rect.getCentreY() - 3.5f,
                               7.0f, 7.0f);

                g.setFont (isSelected ? osui::valueFont (10.0f) : osui::labelFont (10.0f));
                g.setColour (isSelected ? kHeadingText : kBodyText);
                g.drawText (row.name, rect.getX() + 24, rect.getY(), rect.getWidth() - 62,
                            rect.getHeight(), juce::Justification::centredLeft, false);

                g.setFont (osui::labelFont (9.0f));
                g.setColour (kOffText);
                g.drawText (juce::String (row.keyframes),
                            rect.getRight() - 46, rect.getY(), 18, rect.getHeight(),
                            juce::Justification::centredRight, false);

                // The row's action button, drawn only when there is something
                // behind it (stage two). See the class banner.
                if (onRowMenu != nullptr)
                {
                    g.setFont (osui::valueFont (11.0f));
                    g.setColour (hot ? kBodyText : kOffText);
                    g.drawText (juce::String::fromUTF8 ("\xe2\x8b\xae"),
                                rect.getRight() - 26, rect.getY(), 20, rect.getHeight(),
                                juce::Justification::centred, false);
                }
            }

            // Clipped: the panel shows six rows and a table can hold more, so
            // the count of what is not on screen is stated rather than silently
            // dropped.
            if ((int) rows_.size() > visibleRows_)
            {
                g.setFont (osui::labelFont (9.0f));
                g.setColour (kOffText);
                g.drawText ("+" + juce::String ((int) rows_.size() - visibleRows_) + " MORE",
                            listR_.reduced (8, 4), juce::Justification::bottomRight, false);
            }

            if (! addR_.isEmpty())
            {
                g.setColour (kBody.withAlpha (0.7f));
                g.drawRoundedRectangle (addR_.toFloat().reduced (0.5f), 2.0f, 1.0f);
                g.setFont (osui::labelFont (9.5f));
                g.setColour (kOffText);
                g.drawText ("+ ADD COMPONENT", addR_, juce::Justification::centred, false);
            }

            // ---- the frame grid ----------------------------------------------
            g.setColour (kWidgetBg);
            g.fillRoundedRectangle (gridR_.toFloat(), 3.0f);
            g.setColour (kBody);
            g.drawRoundedRectangle (gridR_.toFloat().reduced (0.5f), 3.0f, 1.0f);

            const int here = frames_ > 0 ? cellForFrame (frame_, frames_) : -1;
            const int last = frames_ - 1;

            for (int c = 0; c < kGridCells; ++c)
            {
                const auto cell = cellRect (c);
                const bool isHere = (c == here);
                const bool isKey = frames_ > 0 && isKeyframeCell (c);
                const bool isHot = (hoverCell_ == c);
                const bool isEdge = frames_ > 1
                                 && (frameForCell (c, frames_) == 0
                                     || frameForCell (c, frames_) == last);

                g.setColour (isHot ? osui::kPlotBg.brighter (0.12f) : osui::kPlotBg);
                g.fillRoundedRectangle (cell.toFloat(), 2.0f);

                if (! thumbs_.empty())
                {
                    const auto& points = thumbs_[(size_t) c];
                    const float w = (float) cell.getWidth();
                    const float h = (float) cell.getHeight() - 6.0f;
                    juce::Path shape;
                    for (int i = 0; i < kThumbPoints; ++i)
                    {
                        const float x = (float) cell.getX() + 3.0f
                                      + (w - 6.0f) * i / (float) (kThumbPoints - 1);
                        const float y = (float) cell.getCentreY() - points[(size_t) i] * h * 0.5f;
                        if (i == 0)
                            shape.startNewSubPath (x, y);
                        else
                            shape.lineTo (x, y);
                    }
                    g.setColour (kAccentOsc.base.withAlpha (isHere ? 0.85f : 0.42f));
                    g.strokePath (shape, juce::PathStrokeType (1.0f));
                }

                g.setColour (isHere ? kAccentOsc.base
                                    : isKey ? kAccentOsc.tip
                                            : kBody.withAlpha (isEdge ? 0.9f : 0.6f));
                g.drawRoundedRectangle (cell.toFloat().reduced (0.5f), 2.0f,
                                        isHere ? 1.6f : (isKey ? 1.0f : 0.6f));

                if (isHere)
                {
                    g.setColour (kAccentOsc.base.withAlpha (0.10f));
                    g.fillRoundedRectangle (cell.toFloat(), 2.0f);
                }

                if (isKey)
                {
                    g.setColour (kAccentOsc.tip.withAlpha (0.8f));
                    g.fillRect (cell.getX(), cell.getY(), cell.getWidth(), 2);
                }
            }
        }

        bool isKeyframeCell (int cell) const
        {
            if (frames_ <= 1 || keyframeFrames_.empty())
                return false;

            // A cell is a *sample* of the table, so a keyframe marks a cell when
            // the frame that cell shows is one - the table is sorted and
            // deduplicated in rebuildRows().
            return std::binary_search (keyframeFrames_.begin(), keyframeFrames_.end(),
                                       frameForCell (cell, frames_));
        }

        // ---- state ----------------------------------------------------------
        ErraSynthAudioProcessor& proc_;
        int osc_ = 0;
        std::string frameParam_;

        juce::Rectangle<int> titleR_, headerR_, waveR_, contextR_, ampR_, phaseR_,
                             rulerR_, timelineR_, sliderR_, plotR_, listR_, gridR_,
                             closeR_, pillR_, addR_;
        std::vector<std::pair<int, juce::Rectangle<int>>> segmentRects_;

        std::vector<Row> rows_;
        std::vector<std::array<float, kThumbPoints>> thumbs_;
        std::vector<int> keyframeFrames_;
        std::vector<float> wave_;
        std::vector<float> ampBars_, phaseBars_;
        std::vector<float> fftBuffer_;

        juce::String tableName_;
        juce::String selName_;
        juce::String published_;
        int frames_ = 0;
        int frame_ = 0;
        int version_ = -1;
        int shownFrame_ = -1;
        int lastPaintedFrame_ = -2;
        int selGroup_ = -1;
        int selComp_ = -1;
        int addGroup_ = -1;
        int visibleRows_ = 0;
        int zoom_ = 1;
        bool ampPowerScale_ = true;
        bool rowsChanged_ = false;
        bool draggingSlider_ = false;

        // The draw gesture, in flight. `paintIndex_` is -1 when nothing is being
        // drawn, and that single value is how mouseDrag and mouseUp both know
        // whether there is an edit to continue or to finish - one flag rather
        // than two, so the two handlers cannot disagree about it.
        int paintIndex_ = -1;
        float paintValue_ = 0.0f;
        bool hoverClose_ = false;
        int hoverSeg_ = -1;
        int hoverRow_ = -1;
        int hoverCell_ = -1;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WavetableEditorPage)
    };
}
