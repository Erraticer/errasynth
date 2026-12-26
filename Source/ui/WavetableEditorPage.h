#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "Menu.h"                  // osui::menu: one way to open a popup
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
#include "synth_constants.h"          // vital::kNumOscillatorWaveFrames - the frame axis
#include "WaveModifierPanel.h"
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
//  Row actions edit the selected group. Only Wave Sources have a drawing canvas.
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
    class WavetableEditorPage : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        WavetableEditorPage (ErraSynthAudioProcessor& proc, int oscIndex)
            : proc_ (proc),
              osc_ (juce::jlimit (0, 3, oscIndex)),
              frameParam_ ("osc_" + std::to_string (osc_ + 1) + "_wave_frame")
        {
            addChildComponent (panel_);
            panel_.onEdited = [this] { version_ = -1; syncFromEngine(); repaint(); };
            setWantsKeyboardFocus (true);
            for (auto* button : { &undo_, &redo_, &locate_, &keyButton_, &tools_ })
            {
                addAndMakeVisible (*button);
                button->setColour (juce::TextButton::buttonColourId, kWidgetBg);
                button->setColour (juce::TextButton::textColourOffId, kHeadingText);
            }
            tools_.setTooltip ("Flip or clear the waveform at the editing keyframe");
            tools_.onClick = [this] { showWaveMenu (tools_.getScreenBounds().getBottomLeft()); };
            undo_.setTooltip ("Undo last synth edit");
            redo_.setTooltip ("Redo last synth edit");
            undo_.onClick = [this] { proc_.undoFromEditor(); syncFromEngine(); };
            redo_.onClick = [this] { proc_.redoFromEditor(); syncFromEngine(); };
            locate_.setTooltip ("Go to the source keyframe being edited");
            locate_.onClick = [this] { if (auto* k = editKeyframe()) writeFrame (k->position()); };
            keyButton_.onClick = [this]
            {
                auto* src = selectedWaveSource();
                auto* key = editKeyframe();
                if (! src || ! key || frame_ < 0 || frame_ >= frames_) return;
                const bool remove = key->position() == frame_;
                if (remove && src->numFrames() < 2) return;
                proc_.beginUndoGesture();
                if (remove) src->remove (key);
                else src->insertNewKeyframe (frame_);
                commitKeyframeEdit();
                proc_.endUndoGesture();
            };
            if (proc_.engine().getControls().count (blendParam_))
            {
                blendButton_.setName ("Frame Blend");
                blendButton_.setClickingTogglesState (true);
                blendButton_.setColour (juce::TextButton::buttonColourId, kWidgetBg);
                blendButton_.setColour (juce::TextButton::buttonOnColourId, kAccentOsc.base);
                blendButton_.setColour (juce::TextButton::textColourOffId, kHeadingText);
                blendButton_.setColour (juce::TextButton::textColourOnId, kTextBg);
                blendButton_.onClick = [this]
                {
                    proc_.setControlValue (blendParam_, blendButton_.getToggleState() ? 1.0f : 0.0f);
                    syncFromEngine();
                };
                addAndMakeVisible (blendButton_);
            }
        }

        // ---- callbacks the editor installs ----------------------------------
        //  Close through the editor, not from inside this class: this object
        //  calls whatever destroys it, so it cannot delete itself inside its own
        //  event handler (the same rule the overlay documents).
        ~WavetableEditorPage() override { finishStroke(); }

        std::function<void()> onClose;

        // ---- engine -> screen ------------------------------------------------
        void syncFromEngine()
        {
           #if JUCE_WINDOWS
            // This page covers the preset bar. Mirror its refusal in the name field.
            const auto rejected = proc_.presetWriteRefusedAt();
            const bool showNotice = rejected != 0 && juce::Time::getMillisecondCounter() - rejected < 3500;
            if (showNotice != writeNotice_.isNotEmpty())
            {
                writeNotice_ = showNotice ? proc_.presetWriteReason() : juce::String();
                repaint (pillR_);
            }
           #endif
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
            // Keep one pen stroke on the key where it started. The engine's
            // driven position remains live and is followed again on release.
            const bool drawing = paintIndex_ >= 0 || barDragPanel_ >= 0;
            const int frame = frames > 0
                ? juce::jlimit (0, frames - 1, drawing ? frame_ : juce::roundToInt (driven)) : 0;

            // Keep discrete edits separate from the fractional playback position.
            if (blendButton_.isVisible())
            {
                const bool enabled = engineRawValue (proc_, blendParam_) >= 0.5f;
                const bool morph = engineRawValue (proc_, morphParam_) >= 0.5f;
                const int state = ! enabled ? 0 : morph ? 1 : frames < 2 ? 2 : 3;
                blendButton_.setToggleState (enabled, juce::dontSendNotification);
                if (state != blendState_)
                {
                    blendState_ = state;
                    blendButton_.setButtonText (state == 0 ? "FRAME BLEND  OFF" :
                                                state == 1 ? "BLEND  PAUSED" :
                                                state == 2 ? "BLEND  SINGLE" : "FRAME BLEND  ON");
                    blendButton_.setTooltip (state == 1 ? "Frame Blend is on. Set Spectral Morph to None to hear it." :
                                             state == 2 ? "Frame Blend is on. Add another frame to hear it." :
                                             "Blend adjacent frames with Spectral Morph off. Opposite phases can cancel. Editing still targets one keyframe.");
                    repaint (headerR_);
                }
                const int pos = state == 3 ? juce::roundToInt (100.0f * juce::jlimit (0.0f, (float) (frames - 1), driven)) : -1;
                if (pos != playbackHundredths_)
                {
                    playbackHundredths_ = pos;
                    repaint (headerR_);
                }
            }

            rebuildRows();
            const int history = proc_.undoPosition();
            const bool dataChanged = (history != historyPosition_ || rowsChanged_ ||
                                      version != version_ || frames != frames_
                                      || name != tableName_);

            frames_ = frames;
            historyPosition_ = history;
            frame_ = frame;
            panel_.sync (selGroup_, selComp_, frame_, dataChanged);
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

            syncKeyActions();
            undo_.setEnabled (proc_.canUndo() && ! stroke_);
            redo_.setEnabled (proc_.canRedo() && ! stroke_);
            const int nextView = frames_ <= 1 ? 0 : preferredView_;
            if (view_ != nextView) { view_ = nextView; resized(); repaint(); }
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
        static constexpr int kSpectrumH   = 138;
        static constexpr int kSpectrumGap = 6;
        static constexpr int kRulerH      = 22;

        static constexpr int kFixedH = kTitleH + kHeaderH + kWaveH + kContextH
                                     + kSpectrumH + kRulerH;
        static constexpr int kTimelineH = osui::metrics::kHeight - kFixedH;

        // Four component rows and the action bar (4 x 22 + 22) and five rows of grid cells (5 x 21 plus
        // the gaps, which is 118) have to fit inside the timeline with the two
        // panels' own margins. Below this the list is one row and the grid is
        // unreadable, so it is a floor rather than a preference.
        //
        // Checked only in the builds that have this page. It is the oscillator's
        // editor, and the FX product has no oscillators - so its metrics::kHeight
        // is 625 (no keyboard band) rather than 701, and the remainder would be
        // 61 of arithmetic that never becomes a window there. The class is still
        // compiled into that target because ErraSynthEditor.cpp includes this
        // header, which is why the floor has to say where it applies rather than
        // be deleted.
        #if ! ERRA_FX_ONLY
        static_assert (kTimelineH >= 132,
                       "the wavetable editor's timeline has no room left");
        #endif

        static constexpr int kSideMargin  = 10;   // content inset, both sides
        static constexpr int kGridCols    = 16;
        static constexpr int kGridRows    = 5;
        static constexpr int kGridCells   = kGridCols * kGridRows;
        static constexpr int kNumBars     = 64;   // bins aggregated into one bar
        static constexpr int kThumbPoints = 13;

        // The frame axis is 257 positions wide - vital::kNumOscillatorWaveFrames,
        // the same axis Vital's own organizer draws. A cell names a position by a
        // FIXED mapping (positionForCell), not one scaled to however many frames
        // the table happens to hold.
        //
        // That distinction is the whole point of the keyframe layer. A double
        // click has to be able to say "put a keyframe HERE", and with a scaled
        // mapping the same cell means a different position before and after the
        // click that created one: a one-frame table maps all eighty cells onto
        // frame 0, so a "create" there could only ever produce the frame that
        // already exists, and the table could only grow one frame per click no
        // matter which cell was aimed at. Fixed positions make the grid a
        // coordinate system the user can point into; the table's length is
        // content inside it.
        //
        // It is what Vital does: WavetableOrganizer::resized() sets
        // frame_width_ = width / (max_frames_ - 1) once, and the handles, the
        // playhead and the hit test all read that one scale.
        static constexpr int kMaxFrames = vital::kNumOscillatorWaveFrames;

        // The two spectrum panels. The measurements live here rather than in
        // paintSpectrum() because the editor reads all of them backwards - a drag
        // has to know what height means and where bar i starts - and two copies
        // of "the bars start 10px in" is how a picture and its own hit-testing
        // drift apart.
        static constexpr int kSpectrumBins = (int) vital::WaveFrame::kWaveformSize / 2;
        static constexpr float kSpectrumPadX = 10.0f;
        static constexpr float kSpectrumAmpH = 105.0f;      // full-scale bar height
        static constexpr float kSpectrumPhaseH = 56.0f;    // full-scale tick height
        static constexpr float kSpectrumBarGap = 2.0f;     // gap between bars
        // The amplitude axis: a peak-hold magnitude in dB, tilted 3 dB/octave so
        // the top octaves are not a flat line of stubs. barToAmplitude() undoes
        // exactly this, and it has to stay undone in step with these numbers.
        static constexpr float kSpectrumMinDb = -30.0f;
        static constexpr float kSpectrumMaxDb = 50.0f;
        static constexpr float kSpectrumDbRange = kSpectrumMaxDb - kSpectrumMinDb;
        static constexpr float kSpectrumDbPerOctave = 3.0f;
        static constexpr int kRowH        = 22;
        static constexpr int kCellGap     = 2;

        void resized() override
        {
            auto r = getLocalBounds();

            titleR_    = r.removeFromTop (kTitleH);
            headerR_   = r.removeFromTop (kHeaderH);
            waveR_     = r.removeFromTop (kWaveH);
            contextR_  = r.removeFromTop (kContextH);
            panel_.setBounds (contextR_.withTrimmedLeft (207).withTrimmedRight (12));
            // The two spectra are panels, so they take the same side margin the
            // waveform's content does - a panel that ran edge to edge would make
            // the page read as three different widths.
            auto spectra = r.removeFromTop (kSpectrumH).reduced (kSideMargin, 0);
            ampR_ = spectra.removeFromLeft ((spectra.getWidth() - kSpectrumGap) / 2);
            phaseR_ = spectra.withTrimmedLeft (kSpectrumGap);
            rulerR_    = r.removeFromTop (kRulerH);
            timelineR_ = r;

            const auto content = waveR_.reduced (kSideMargin, 10);
            sliderR_ = content.withWidth (14);
            plotR_ = content.withTrimmedLeft (42);
            stackR_ = {};
            if (view_ == 1)
            {
                stackR_ = plotR_.removeFromRight (plotR_.getWidth() * 27 / 100);
                plotR_.removeFromRight (8);
            }
            else if (view_ == 2)
            {
                stackR_ = plotR_;
                plotR_ = {};
            }

            listR_ = timelineR_.withWidth (260).reduced (kSideMargin, 0);
            gridR_ = timelineR_.withTrimmedLeft (276).withTrimmedRight (10);

            closeR_ = { titleR_.getRight() - 40, titleR_.getY() + 7, 30, 30 };
            const int width = juce::jlimit (0, 300, titleR_.getWidth() - 550);
            pillR_ = { titleR_.getCentreX() - width / 2, titleR_.getY() + 9, width, 26 };
            blendButton_.setBounds (closeR_.getX() - 158, pillR_.getY(), 144, 26);

            undo_.setBounds (160, 9, 52, 26);
            redo_.setBounds (216, 9, 52, 26);
            keyButton_.setBounds (getWidth() - 120, contextR_.getY() + 18, 108, 30);
            tools_.setBounds (228, contextR_.getY() + 18, 96, 30);
            locate_.setBounds (getWidth() - 224, contextR_.getY() + 18, 98, 30);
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
            paintStack (g);
            paintSpectrum (g, ampR_, false);
            paintSpectrum (g, phaseR_, true);
            paintRuler (g);
            paintTimeline (g);
        }

        juce::String helpAt (juce::Point<int> p, int seg, int row, int cell) const
        {
            if (seg >= 0)
                switch (segmentRects_[(size_t) seg].first)
                {
                    case kSeg2D: return "Show the waveform in 2D";
                    case kSegSplit: return "Edit the source on the left and browse the output on the right";
                    case kSeg3D: return "Browse the rendered table. Drag up for later frames";
                    case kSegNorm: return "Normalize the entire table after edits. This changes output level";
                    case kSegPower: return "Expand quiet bars on the amplitude display";
                    case kSegLinear: return "Use the linear bar height scale";
                    default: return "Zoom the waveform vertically without changing the sound";
                }
            if (closeR_.contains (p)) return "Close the editor and keep edits (Esc)";
            if (pillR_.contains (p)) return writeNotice_.isNotEmpty() ? writeNotice_ : tableName_;
            if (addR_.contains (p)) return "Add a modifier to this group or start a new wave source";
            if (upR_.contains (p)) return "Previous components";
            if (downR_.contains (p)) return "Next components";
            if (row >= 0) return rows_[(size_t) row].name + "  /  Right-click for component actions";
            if (rulerHit (p)) return "Click a key marker or drag along the ticks to browse frames";
            if (sliderR_.contains (p) && frames_ > 1) return "Drag up for later frames. Left and right arrows step one frame";
            if (cell >= 0 && selectedComponent() && selectedComponent()->hasKeyframes())
            {
                if (isKeyframeCell (cell))
                    return keyframeFrames_.size() == 1 ? "The last keyframe is protected"
                        : "Double-click to remove the key at frame " + juce::String (gridFrame (cell, frames_) + 1);
                return "Double-click to add a key at frame " + juce::String (positionForCell (cell) + 1);
            }
            return {};
        }

        // ---- mouse ----------------------------------------------------------
        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();
            const int target = stackR_.contains (p) && frames_ > 1 ? stackFrameAt (p.y) : -1;
            if (target != stackHover_)
            {
                stackHover_ = target;
                repaint (stackR_);
            }
            const int ruler = rulerHit (p) ? rulerFrame (p) : -1;
            if (ruler != hoverFrame_)
            {
                hoverFrame_ = ruler;
                repaint (contextR_);
                repaint (rulerR_);
            }
            const bool close = closeR_.contains (p);
            const int seg = segmentedAt (p);
            const int row = rowAt (p);
            const int cell = cellAt (p);

            // Which bar of which spectrum the pointer is over, or -1. The panels
            // are editors now, so the hover has to be tracked for the same reason
            // the list row and the frame cell are: the picture has to say what a
            // press would land on before the press happens.
            const bool drawable = editKeyframe() != nullptr;
            const int barPanel = ! drawable ? -1
                               : (ampR_.contains (p) ? 0 : (phaseR_.contains (p) ? 1 : -1));
            const int bar = barPanel < 0 ? -1 : barAt (barPanel == 0 ? ampR_ : phaseR_, p.x);

            if (close != hoverClose_ || seg != hoverSeg_
                || row != hoverRow_ || cell != hoverCell_
                || barPanel != barHoverPanel_ || bar != barHover_)
            {
                hoverClose_ = close;
                hoverSeg_ = seg;
                hoverRow_ = row;
                hoverCell_ = cell;
                barHoverPanel_ = barPanel;
                barHover_ = bar;
                repaint();
            }

            // A canvas that can be drawn on says so with the cursor, the way a
            // text field does - and the plot and the two spectra are the regions
            // on the page whose cursor is not the generic hand.
            setTooltip (plotR_.contains (p) && drawable ? juce::String ("Drag to draw")
                        : stackR_.contains (p) && frames_ > 1 ? juce::String ("Drag vertically to browse frames")
                        : helpAt (p, seg, row, cell));
            setMouseCursor (plotR_.contains (p) && drawable
                            ? juce::MouseCursor::CrosshairCursor
                             : (stackR_.contains (p) || (sliderR_.contains (p) && frames_ > 1)
                                   ? juce::MouseCursor::UpDownResizeCursor
                                   : (ruler >= 0 ? juce::MouseCursor::LeftRightResizeCursor
                                   : (close || seg >= 0 || row >= 0 || cell >= 0 || barPanel >= 0
                                      || addR_.contains (p) || upR_.contains (p) || downR_.contains (p)
                                   ? juce::MouseCursor::PointingHandCursor
                                   : juce::MouseCursor::NormalCursor))));
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            setTooltip ({});
            if (hoverFrame_ >= 0) { hoverFrame_ = -1; repaint (rulerR_); repaint (contextR_); }
            if (stackHover_ >= 0) { stackHover_ = -1; repaint (stackR_); }
            if (hoverClose_ || hoverSeg_ >= 0 || hoverRow_ >= 0 || hoverCell_ >= 0
                || barHoverPanel_ >= 0)
            {
                hoverClose_ = false;
                hoverSeg_ = -1;
                hoverRow_ = -1;
                hoverCell_ = -1;
                barHoverPanel_ = -1;
                barHover_ = -1;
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
            if (rulerHit (p))
            {
                if (e.mods.isPopupMenu()) return;
                draggingRuler_ = true;
                hoverFrame_ = -1;
                writeFrame (rulerFrame (p));
                return;
            }
            if (stackR_.contains (p))
            {
                if (e.mods.isPopupMenu()) return;
                stackHover_ = -1;
                draggingStack_ = true;
                scrubStack (p.y);
                return;
            }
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
                    showWaveMenu (e.getScreenPosition());
                    return;
                }

                beginStroke();
                paintIndex_ = waveIndexAt (p.x);
                paintValue_ = waveValueAt (p.y);
                paintTo (paintIndex_, paintIndex_, paintValue_, paintValue_);
                return;
            }

            // The two spectra, which are editors as well as read-outs. A press
            // sets the bar under the pointer straight away, so a single click is
            // one bar rather than a gesture that needs a drag to do anything - the
            // same rule the canvas above follows.
            if (editKeyframe() != nullptr && (ampR_.contains (p) || phaseR_.contains (p)))
            {
                const bool phase = phaseR_.contains (p);
                const auto panel = phase ? phaseR_ : ampR_;

                if (e.mods.isPopupMenu())
                {
                    barHover_ = barAt (panel, p.x);
                    barHoverPanel_ = phase ? 1 : 0;
                    showSpectrumMenu (phase, e.getScreenPosition());
                    return;
                }

                beginStroke();
                barDragPanel_ = phase ? 1 : 0;
                barDragIndex_ = barAt (panel, p.x);
                barDragValue_ = barValueAt (panel, p.y, phase);
                paintSpectrumTo (phase, barDragIndex_, barDragIndex_, barDragValue_, barDragValue_);
                return;
            }

            if (listR_.contains (p))
            {
                if (const int row = rowAt (p); row >= 0)
                {
                    const bool menu = e.mods.isPopupMenu() || p.x >= rowRect (row - firstRow_).getRight() - 28;
                    selectRow (row);
                    if (menu) componentMenu (false, e.getScreenPosition());
                    return;
                }
                if (addR_.contains (p)) componentMenu (true, e.getScreenPosition());
                else if (upR_.contains (p)) scrollList (-visibleRows_);
                else if (downR_.contains (p)) scrollList (visibleRows_);
                return;
            }

            if (gridR_.contains (p))
            {
                const int cell = cellAt (p);
                if (cell < 0)
                    return;

                if (e.mods.isPopupMenu())
                {
                    showFrameMenu (cell, e.getScreenPosition());
                    return;
                }

                applyCell (cell);
            }
        }

        // A double click on a cell is the keyframe layer: create at that position,
        // or remove the keyframe already there. It runs after mouseDown, so the
        // single click has already moved the frame onto the cell - which is the
        // right order, because the frame the user is looking at when they aim is
        // the one the create should land next to.
        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();
            if (e.mods.isPopupMenu() || ! gridR_.contains (p))
                return;

            if (const int cell = cellAt (p); cell >= 0)
                toggleKeyframeAtCell (cell);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (draggingRuler_)
            {
                const int next = rulerFrame (e.getPosition());
                if (next != frame_) writeFrame (next);
                return;
            }
            if (draggingStack_) { scrubStack (e.getPosition().y); return; }
            if (draggingSlider_)
            {
                applySlider (e.getPosition().y);
                return;
            }

            // A spectrum drag, tracking the pointer exactly as the canvas does:
            // each event fills the span between the last sampled bar and this one,
            // so a fast sweep lands a ramp instead of a dotted row of bars.
            if (barDragPanel_ >= 0 && editKeyframe() != nullptr)
            {
                const bool phase = barDragPanel_ == 1;
                const auto panel = phase ? phaseR_ : ampR_;
                const auto p = e.getPosition();
                const int index = barAt (panel, p.x);
                barHoverPanel_ = barDragPanel_;
                barHover_ = index;
                const float value = barValueAt (panel, p.y, phase);

                if (index != barDragIndex_)
                {
                    paintSpectrumTo (phase, barDragIndex_, index, barDragValue_, value);
                    barDragIndex_ = index;
                }
                else if (std::abs (value - barDragValue_) > 0.005f)
                {
                    //  The same bar, a new height: the up/down drag. It used to
                    //  write nothing at all, because the only branch that writes
                    //  was "the pointer crossed into another bar" - so a phase or
                    //  amplitude could be set by clicking and then only ever
                    //  changed again sideways, never vertically.
                    //
                    //  The value goes in at both ends on purpose:
                    //  paintSpectrumTo() fills by slope between its two ends and
                    //  keeps `from` when there is only one bar, so passing the old
                    //  reading as `from` writes back exactly what is already
                    //  stored.
                    paintSpectrumTo (phase, index, index, value, value);
                }

                barDragValue_ = value;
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

                else if (value != paintValue_)
                    paintTo (index, index, value, value);
                paintValue_ = value;
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            draggingRuler_ = draggingStack_ = false;
            draggingSlider_ = false;

            if (barDragPanel_ >= 0)
            {
                barHover_ = barHoverPanel_ = -1;
                barDragPanel_ = -1;
                barDragIndex_ = -1;

                // The whole table now, the way the canvas's release does it: an
                // oscillator can be reading any frame, so a release is the point
                // at which the edit has to be true everywhere.
                if (auto* creator = proc_.engine().getWavetableCreator (osc_); creator != nullptr)
                    creator->render();

                // Deliberately NOT shownFrame_ = -1: that hands the picture back
                // to syncFromEngine(), which would re-derive the bars from the
                // engine and undo the shape the hand just drew. See
                // applyBarsToFrame.
                //
                // The whole grid, though: this release ran a full render, and
                // with full normalize on that rescales every frame - the other
                // cells are pictures of frames that just changed height too.
                refreshFramePreview (false, true);
                published_.clear();    // and republish, so a probe sees the curve
                repaint();
            }

            if (paintIndex_ >= 0)
            {
                paintIndex_ = -1;

                // The whole table now, not just the frame the drag kept current:
                // a release is the point at which the edit has to be true
                // everywhere, because an oscillator can be reading any frame.
                if (auto* creator = proc_.engine().getWavetableCreator (osc_); creator != nullptr)
                    creator->render();

                // Read the result back in this same event. Parking shownFrame_
                // at -1 handed that read to the next 40 Hz poll, so the curve sat
                // still for a beat after the release and then moved on its own -
                // which is what made a release read as broken rather than as the
                // table's own normalization doing its job. The grid is re-read in
                // full for the same reason it is on the spectrum release: this
                // render rebuilt every frame.
                refreshFramePreview (true, true);
                published_.clear();    // and republish, so a probe sees the curve
                repaint();
            }
            finishStroke();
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
            if (stroke_ || draggingRuler_ || draggingStack_ || draggingSlider_) return false;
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
            //
            // The samples are part of it too, and for the same reason one step
            // further in: a drag on the canvas does NOT move the frame, so with
            // the frame in the stamp and the samples out of it every sample could
            // change while the line stayed unpublished. Measured 2026-10-11 (the
            // wt_draw work): twelve wtpaint spans landed and the wtcurve line did
            // not move until the release cleared published_, which reads exactly
            // like "the drag wrote nothing". The stamp has to be a function of
            // what the line prints.
            const juce::String digest = curveDigest();

            // The keyframe marks are part of the stamp for the same reason the
            // samples are, one step further out: adding or removing a keyframe
            // changes no frame number, and the table's length does not move
            // either when the edit lands between two existing keyframes - so
            // without them here the line that describes the layer would sit stale
            // through the one edit that is entirely about it.
            juce::String marks;
            for (int position : keyframeFrames_)
                marks += " " + juce::String (position);

            const juce::String stamp = getScreenBounds().toString()
                                     + " v" + juce::String (version_)
                                     + " f" + juce::String (frames_)
                                     + " F" + juce::String (frame_)
                                     + " n" + juce::String ((int) rows_.size())
                                     + " s" + juce::String (selGroup_) + ":" + juce::String (selComp_)
                                     + " k" + juce::String (marks.hashCode())
                                     + " c" + juce::String (digest.hashCode());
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
                            + "  norm " + juce::String (normalizeOn() ? 1 : 0)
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
                curve += digest;

            moddrag::trace (curve);

            // The keyframe layer's own answer, so a probe can tell "the grid did
            // nothing" apart from "the grid did something the curve does not
            // show" - a create at a position far from the frame being edited
            // moves neither the curve nor the frame count in a way the two lines
            // above would reveal.
            auto* selComp = selectedComponent();
            moddrag::trace ("wtkeys  osc " + juce::String (osc_ + 1)
                            + "  frames " + juce::String (frames_)
                            + "  frames_here " + juce::String (selComp != nullptr
                                                                   ? selComp->numFrames() : 0)
                            + "  marks " + juce::String ((int) keyframeFrames_.size())
                            + "  pos" + (marks.isEmpty() ? juce::String (" -") : marks));
        }

        // The 32 samples `wtcurve` prints, as one string, so the line and the
        // stamp that decides whether to print it are the same function of the
        // same state. See the note in publishGeometry().
        juce::String curveDigest()
        {
            juce::String out;

            auto* keyframe = editKeyframe();
            if (keyframe == nullptr)
                return out;

            auto* frame = keyframe->wave_frame();
            if (frame == nullptr)
                return out;

            const int size = vital::WaveFrame::kWaveformSize;
            const int stride = juce::jmax (1, size / 32);
            for (int i = 0; i < size; i += stride)
                out += "  " + juce::String (frame->time_domain[i], 4);

            return out;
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
            output_.clear();

            const auto* data = table != nullptr ? table->getAllData() : nullptr;
            if (data == nullptr || frame < 0 || frame >= data->num_frames)
                return;

            // Keep the rendered frame distinct from the key the pen and FFT edit.
            const auto* buffer = table->getBuffer (frame);
            if (! buffer) return;
            output_.assign (buffer, buffer + vital::Wavetable::kWaveformSize);
            if (auto* key = editKeyframe(); key && (rows_.size() > 1 || key->position() != frame))
            {
                const auto* samples = key->wave_frame()->time_domain;
                wave_.assign (samples, samples + vital::Wavetable::kWaveformSize);
            }
            else
                wave_ = output_;
        }

        // Thumbnails for the whole table, cached against the version. A 257
        // frame table is half a megabyte of floats, so re-reading it on every
        // poll would be work nobody sees; the version only moves when the table
        // is actually rebuilt.
        void rebuildFrameData (vital::Wavetable* table, int frames)
        {
            thumbs_.clear();
            layers_.clear();
            stackImage_ = {};

            if (table == nullptr || frames <= 0)
                return;

            thumbs_.resize ((size_t) kGridCells);
            if (frames > 1)
            {
                const int count = juce::jmin (33, frames);
                layers_.resize ((size_t) count);
                for (int j = 0; j < count; ++j)
                {
                    const int pos = juce::roundToInt ((float) j * (frames - 1) / (count - 1));
                    auto& layer = layers_[(size_t) j];
                    if (const auto* buffer = table->getBuffer (pos))
                        for (size_t i = 0; i < layer.size(); ++i)
                            layer[i] = buffer[i * (vital::Wavetable::kWaveformSize - 1) / (layer.size() - 1)];
                }
            }

            for (int cell = 0; cell < kGridCells; ++cell)
                fillThumb (table, cell, frames);
        }

        // One cell's points, read from the frame that cell shows. Split out of
        // the loop above because a drag rewrites the table one frame at a time
        // and only that cell has to be re-read - see refreshThumbForFrame.
        void fillThumb (vital::Wavetable* table, int cell, int frames)
        {
            if (table == nullptr || cell < 0 || cell >= (int) thumbs_.size())
                return;

            constexpr int kSize = (int) vital::Wavetable::kWaveformSize;

            auto& points = thumbs_[(size_t) cell];
            points.fill (0.0f);

            const vital::mono_float* buffer = table->getBuffer (gridFrame (cell, frames));
            if (buffer == nullptr)
                return;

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

        //  The grid has to follow a drawing gesture, and the cache above cannot
        //  see one happen. `version` is WavetableData::version, and the only
        //  thing that moves it is setNumFrames() building a new buffer
        //  (wavetable.cpp:52) - a frame that changes SHAPE at the same length
        //  leaves it exactly where it was. syncFromEngine() rebuilds the whole
        //  grid on `version != version_`, so an edit never triggered a rebuild
        //  and the cell under the hand kept drawing the frame from before the
        //  drag. That is the "thumbnails do not refresh" report.
        //
        //  Only the cells that show this frame are re-read: during a drag that
        //  is the one under the pointer, and it keeps the per-event cost at one
        //  2048-sample pass instead of eighty.
        void refreshThumbForFrame (int frame)
        {
            auto* table = proc_.engine().getWavetable (osc_);
            if (table == nullptr || frames_ <= 0 || thumbs_.empty())
                return;

            for (int cell = 0; cell < (int) thumbs_.size(); ++cell)
                if (gridFrame (cell, frames_) == frame)
                    fillThumb (table, cell, frames_);
        }

        // The position a grid cell names. Fixed - see kMaxFrames - so position
        // 256 lands on the last cell and the two ends of the axis are the two ends
        // of the grid however long the table is.
        static int positionForCell (int cell)
        {
            return juce::jlimit (0, kMaxFrames - 1,
                                 (int) std::lround (cell * (kMaxFrames - 1) / (double) (kGridCells - 1)));
        }

        // The cell a position is on: the inverse of positionForCell, with the same
        // rounding. It is the single definition of "that keyframe is on that
        // cell", shared by the paint, the double click and the menu - so a mark
        // that is drawn is exactly a mark that a click removes. Two definitions
        // (a distance test for the click, an index test for the paint) would let
        // a mark exist that cannot be deleted, or a delete happen on a cell that
        // shows nothing.
        static int cellForPosition (int position)
        {
            return juce::jlimit (0, kGridCells - 1,
                                 (int) std::lround (position * (kGridCells - 1) / (double) (kMaxFrames - 1)));
        }

        // The frame a cell draws. Reading past the end of the table clamps to its
        // last frame (Wavetable::clampFrame), so the cells to the right of the
        // last keyframe all show that frame - which is the honest picture: those
        // positions ARE the same frame until something puts a keyframe there.
        static int frameForCell (int cell, int frames)
        {
            return juce::jlimit (0, juce::jmax (0, frames - 1), positionForCell (cell));
        }

        // True for a cell whose position the table has no frame for. Drawn empty,
        // so the axis ends where the table ends rather than at the right-hand edge
        // of a grid that is always eighty cells wide.
        static bool cellBeyondTable (int cell, int frames)
        {
            return frames > 0 && positionForCell (cell) > frames - 1;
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
            constexpr int kAnalysisBins = kSpectrumBins;

            if ((int) fftBuffer_.size() < kFftFloats)
                fftBuffer_.assign ((size_t) kFftFloats, 0.0f);
            std::fill (fftBuffer_.begin(), fftBuffer_.end(), 0.0f);
            for (int i = 0; i < kFrameSize && i < (int) wave_.size(); ++i)
                fftBuffer_[(size_t) i] = wave_[(size_t) i];

            vital::FFT<vital::WaveFrame::kWaveformBits>::transform()
                ->transformRealForward (fftBuffer_.data());
            const auto* bins = reinterpret_cast<const std::complex<float>*> (fftBuffer_.data());

            constexpr float kBinScale = 1.0f / (float) kAnalysisBins;

            // Log frequency axis, the same one our spectrum view uses: bar i
            // owns the bins barBinRange() gives it - logarithmic above the
            // bottom third, one bar per harmonic below it - and keeps the
            // loudest of them. Peak-hold rather than average, because one strong
            // harmonic falling between two bars would otherwise disappear from
            // the picture. The range comes from barBinRange() so the editor's
            // write-back cannot disagree with it.
            for (int i = 0; i < kNumBars; ++i)
            {
                int from = 0, to = 0;
                barBinRange (i, from, to);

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
                //  The tilt comes from the bar's own bin set (barTiltDb), not from
                //  its position on the axis: those are two different things now
                //  that the bottom of the axis is one bar per harmonic, and the
                //  write-back undoes this line with the same function.
                const float db = vital::utils::magnitudeToDb (juce::jmax (1.0e-9f, amp))
                                 + barTiltDb (i);
                ampBars_[(size_t) i] = juce::jlimit (0.0f, 1.0f, (db - kSpectrumMinDb) / kSpectrumDbRange);
                phaseBars_[(size_t) i] = juce::jlimit (-1.0f, 1.0f,
                                                       peakPhase / juce::MathConstants<float>::pi);
            }
        }

        void rebuildRows()
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_);
            const int groups = creator != nullptr ? creator->numGroups() : 0;

            std::vector<Row> rows;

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
                    row.isSource = ci == 0;
                    row.name = juce::String (WavetableComponentFactory::getComponentName (
                                                component->getType()));
                    if (row.name.isEmpty())
                        row.name = "-";
                    rows.push_back (row);
                }
            }

            const bool changed = rows.size() != rows_.size() ||
                ! std::equal (rows.begin(), rows.end(), rows_.begin(), [] (const Row& a, const Row& b) {
                    return a.group == b.group && a.component == b.component && a.type == b.type && a.keyframes == b.keyframes;
                });
            if (changed) rowsChanged_ = true;

            rows_ = std::move (rows);

            // The selection is kept as a (group, component) pair rather than as
            // a row index: rows are rebuilt from the creator on every sync, and
            // a row index would drift the moment one is inserted. It is resolved
            // HERE, before the keyframe marks are read, because the marks are the
            // selected component's.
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

            // The marks on the ruler and the frame grid are the SELECTED
            // component's keyframes, not the union across the chain.
            //
            // A union answers a different question from the one the grid is
            // asked. The grid's marks say what a double click on that cell would
            // do, and that click lands on the selected component alone - so a
            // union would draw a mark where a click deletes nothing, and a
            // keyframe the click IS about to remove could be hidden by another
            // component's sharing the position.
            keyframeFrames_.clear();
            keyframeCells_.clear();

            if (auto* component = selectedComponent(); component != nullptr
                && component->hasKeyframes())
            {
                const int count = component->numFrames();
                keyframeFrames_.reserve ((size_t) count);
                for (int k = 0; k < count; ++k)
                    if (auto* keyframe = component->getFrameAt (k))
                        keyframeFrames_.push_back (keyframe->position());

                std::sort (keyframeFrames_.begin(), keyframeFrames_.end());
                keyframeFrames_.erase (std::unique (keyframeFrames_.begin(), keyframeFrames_.end()),
                                       keyframeFrames_.end());

                // The cells those positions land on, deduplicated. Paint looks up
                // a cell here rather than mapping positions itself, so the mark
                // and the click cannot disagree about which cell a keyframe is on.
                keyframeCells_.reserve (keyframeFrames_.size());
                for (int position : keyframeFrames_)
                    keyframeCells_.push_back (cellForPosition (position));

                std::sort (keyframeCells_.begin(), keyframeCells_.end());
                keyframeCells_.erase (std::unique (keyframeCells_.begin(), keyframeCells_.end()),
                                      keyframeCells_.end());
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
            visibleRows_ = juce::jlimit (0, juce::jmax (0, (listR_.getHeight() - 30) / kRowH), (int) rows_.size());
            firstRow_ = juce::jlimit (0, (int) rows_.size() - visibleRows_, firstRow_);
            auto footer = listR_.reduced (2, 3).removeFromBottom (20);
            upR_ = rangeR_ = downR_ = {};
            if ((int) rows_.size() > visibleRows_)
            {
                downR_ = footer.removeFromRight (25);
                rangeR_ = footer.removeFromRight (66);
                upR_ = footer.removeFromRight (25);
            }
            addR_ = footer;
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (! listR_.contains (e.getPosition()) || wheel.deltaY == 0.0f)
                return juce::Component::mouseWheelMove (e, wheel);
            scrollList (wheel.deltaY > 0 ? -1 : 1);
        }

        void scrollList (int delta)
        {
            firstRow_ = juce::jlimit (0, (int) rows_.size() - visibleRows_, firstRow_ + delta);
            hoverRow_ = -1;
            repaint (listR_);
        }

        // Menu callbacks can outlive the editor or the selected source. Capture
        // a snapshot only on opening, never in the audio or UI polling loop.
        void showEditMenu (juce::PopupMenu& menu, juce::Point<int> point, std::function<void (int)> action)
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_);
            if (! creator) return;
            juce::Component::SafePointer<WavetableEditorPage> safe (this);
            osui::menu::showAt (menu, *this, point,
                [safe, before = creator->stateToJson(), group = selGroup_, component = selComp_,
                 action = std::move (action)] (int result)
                {
                    if (! result || ! safe || group != safe->selGroup_ || component != safe->selComp_) return;
                    auto* current = safe->proc_.engine().getWavetableCreator (safe->osc_);
                    if (current && current->stateToJson() == before) action (result);
                });
        }

        void componentMenu (bool add, juce::Point<int> point)
        {
            using namespace wavechain;
            auto* creator = proc_.engine().getWavetableCreator (osc_);
            auto* c = selectedComponent();
            if (! creator || (! add && ! c)) return;
            Target target { selGroup_, selComp_, -1 };
            juce::PopupMenu menu;
            if (add)
            {
                if (c)
                {
                    menu.addSectionHeader ("Add to group " + juce::String (selGroup_ + 1));
                    for (int i = 0; i < Factory::numModifierTypes(); ++i)
                        menu.addItem (addFirst + i, juce::String (Factory::getComponentName (Factory::getModifierType (i))));
                    menu.addSeparator();
                }
                menu.addItem (newSource, "New Wave Source group (saw)");
            }
            else
            {
                menu.addSectionHeader ("Group " + juce::String (selGroup_ + 1) + " / " + selName_);
                if (selComp_ > 0 && c->getType() >= Factory::kBeginModifierTypes)
                {
                    int distance = kMaxFrames;
                    for (int i = 0; i < c->numFrames(); ++i)
                    {
                        const int d = std::abs (c->getFrameAt (i)->position() - frame_);
                        if (d < distance) { target.key = i; distance = d; }
                    }
                    if (target.key >= 0)
                    {
                        menu.addSectionHeader ("Edit key at frame " + juce::String (c->getFrameAt (target.key)->position() + 1));
                        for (int i = 0; i < 3; ++i)
                            menu.addItem (presetFirst + i, presetName (c->getType(), i));
                        menu.addSeparator();
                    }
                    menu.addItem (moveUp, "Move up", allowed (*creator, target, moveUp));
                    menu.addItem (moveDown, "Move down", allowed (*creator, target, moveDown));
                }
                const bool source = selComp_ == 0;
                menu.addItem (duplicate, source ? "Duplicate source group" : "Duplicate at end", allowed (*creator, target, duplicate));
                menu.addItem (wavechain::remove, source ? "Remove group and modifiers" : "Remove modifier",
                              allowed (*creator, target, wavechain::remove));
            }
            // A preset, undo or Agent edit may replace the whole table while the popup is open.
            juce::Component::SafePointer<WavetableEditorPage> safe (this);
            showEditMenu (menu, point, [safe, target] (int choice) mutable {
                if (! safe || ! choice) return;
                auto* current = safe->proc_.engine().getWavetableCreator (safe->osc_);
                if (! current) return;
                if (! wavechain::apply (safe->proc_, *current, target, choice) || ! safe) return;
                safe->selGroup_ = target.group;
                safe->selComp_ = target.component;
                safe->version_ = -1;
                safe->published_.clear();
                safe->syncFromEngine();
                int index = safe->selIndex();
                if (index < safe->firstRow_) safe->scrollList (index - safe->firstRow_);
                else if (index >= safe->firstRow_ + safe->visibleRows_)
                    safe->scrollList (index - safe->firstRow_ - safe->visibleRows_ + 1);
            });
        }

        // ---- writes ---------------------------------------------------------
        void syncKeyActions()
        {
            auto* target = editKeyframe();
            const bool editing = target != nullptr && ! panel_.isVisible() && frames_ > 0;
            tools_.setVisible (editing);
            locate_.setVisible (editing);
            keyButton_.setVisible (editing);
            if (editing)
            {
                const bool exact = target->position() == frame_;
                keyButton_.setTooltip (exact ? "Remove the key at this frame (keep at least one)"
                                              : "Insert a key at this exact frame");
                locate_.setEnabled (! exact && target->position() < frames_);
                keyButton_.setButtonText (exact ? "REMOVE KEY" : "ADD KEY");
                keyButton_.setEnabled (! exact || selectedWaveSource()->numFrames() > 1);
            }
        }

        void writeFrame (int frame)
        {
            if (frames_ <= 0)
                return;

            const int value = juce::jlimit (0, frames_ - 1, frame);
            frame_ = value;
            // Keep the trace, spectra and frame number together even before the next timer tick.
            shownFrame_ = -1;
            if (auto* table = proc_.engine().getWavetable (osc_))
            {
                readFrame (table, value);
                rebuildSpectra();
                shownFrame_ = value;
            }
            syncKeyActions();
            // Use the oscillator view's scrub path. Nothing here holds engine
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

        // The same marked key drives its thumbnail, click, menu and deletion.
        int gridFrame (int cell, int count) const
        {
            for (int pos : keyframeFrames_)
                if (cellForPosition (pos) == cell && pos < count) return pos;
            return frameForCell (cell, count);
        }

        void applyCell (int cell)
        {
            // frameForCell clamps to the table's last frame, so a cell past the
            // end of the table moves the frame to that end rather than failing.
            writeFrame (gridFrame (cell, frames_));
        }

        // ---- the keyframe layer ---------------------------------------------
        //  Double clicking a cell adds a keyframe at that position, or removes the
        //  one already on it - Vital's rule exactly (wavetable_organizer.cpp's
        //  mouseDoubleClick: a frame under the pointer is deleted, empty space
        //  creates one there).
        //
        //  This is what the grid was missing. It could move the frame, and it
        //  lit the cell that was current, but with a fresh table - one keyframe -
        //  every position mapped onto frame 0, so there was no cell that could
        //  mean a position the table did not already have. Fixed positions
        //  (kMaxFrames) are what let a click say "here", and this is the click.
        void toggleKeyframeAtCell (int cell)
        {
            auto* component = selectedComponent();
            if (component == nullptr || ! component->hasKeyframes())
                return;

            int landOn = -1;

            if (auto* hit = keyframeAtCell (component, cell); hit != nullptr)
            {
                // A component with no keyframes renders as nothing and the chain
                // is built on at least one (Wavetable::loadDefaultWavetable), so
                // the last keyframe stays. Vital allows the delete to empty the
                // list; there is nothing this page could do with a component in
                // that state, so it declines instead.
                if (component->numFrames() <= 1)
                    return;
                beginStroke();
                component->remove (hit);
            }
            else
            {
                // What the new keyframe contains is not empty: Vital seeds it
                // with the position's own interpolation (WaveSource::
                // createKeyframe renders into the fresh wave_frame), so it
                // sounds like what was already audible there.
                const int target = positionForCell (cell);
                beginStroke();
                component->insertNewKeyframe (target);
                landOn = target;
            }

            commitKeyframeEdit (landOn);
            finishStroke();
        }

        // The keyframe a cell means: the one whose position lands on that cell,
        // by the same mapping the marks are drawn with. Shared by the double
        // click, the right-click menu and nothing else - one definition, so a
        // mark that is drawn is exactly a mark that can be removed.
        static WavetableKeyframe* keyframeAtCell (WavetableComponent* component, int cell)
        {
            if (component == nullptr)
                return nullptr;

            const int count = component->numFrames();
            for (int i = 0; i < count; ++i)
                if (auto* keyframe = component->getFrameAt (i); keyframe != nullptr
                    && cellForPosition (keyframe->position()) == cell)
                    return keyframe;
            return nullptr;
        }

        // Everything a structural edit to the table has to do afterwards.
        //
        // The version is invalidated by hand rather than waited on, and that is
        // the one non-obvious line here. `Wavetable::setNumFrames` returns early
        // when the new count matches the old (wavetable.cpp:38-40), so a keyframe
        // added BETWEEN two others leaves the length - and therefore the table's
        // version - exactly where it was, even though every frame between them was
        // just re-rendered. syncFromEngine() decides whether to re-read the
        // thumbnails with `version != version_`; without this the grid would keep
        // showing the table's old frames after an edit that changed them.
        void commitKeyframeEdit (int landOn = -1)
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_);
            if (creator == nullptr)
                return;

            creator->render();

            version_ = -1;
            shownFrame_ = -1;
            published_.clear();
            syncFromEngine();   // re-read frames, rows, marks and thumbnails

            // The frame a create lands on is written AFTER the sync, not before
            // it: the position is only reachable in a table that has just grown
            // to include it, and syncFromEngine() reads the table's length before
            // it reads the frame. Written into the parameter as well as the page,
            // because the parameter is what the oscillator plays and the page is
            // what the canvas above edits - the two have to agree or the next
            // drag draws into a keyframe nobody is looking at.
            if (landOn >= 0 && frames_ > 0)
            {
                const int value = juce::jlimit (0, frames_ - 1, landOn);
                if (value != frame_)
                {
                    writeFrame (value);
                    published_.clear();
                }
            }

            repaint();
        }

        // Right click on the grid: the two things a press there can do, named.
        // Vital's own organizer carries the same pair
        // (wavetable_organizer.cpp:495-501), with Remove disabled when there is
        // nothing under the pointer to remove.
        void showFrameMenu (int cell, juce::Point<int> screenAt)
        {
            auto* component = selectedComponent();
            if (component == nullptr)
                return;

            const bool has = keyframeAtCell (component, cell) != nullptr;

            juce::PopupMenu menu;
            menu.addSectionHeader ("Frame " + juce::String (1 + (has ? gridFrame (cell, frames_) : positionForCell (cell))));
            menu.addItem (1, "Add keyframe", ! has && component->hasKeyframes());
            menu.addItem (2, "Remove keyframe", has && component->numFrames() > 1);
            menu.addSeparator();
            menu.addItem (3, "Frame grid help");

            //  At the click: the page is the whole overlay, so anchoring here put
            //  every right-click menu in the page's own top-left corner.
            showEditMenu (menu, screenAt,
                                [this, cell] (int result)
                                {
                                    if (result == 1 || result == 2)
                                        toggleKeyframeAtCell (cell);
                                    else if (result == 3)
                                        juce::AlertWindow::showMessageBoxAsync (
                                            juce::MessageBoxIconType::InfoIcon,
                                            "Frame grid",
                                            "Click a marked cell to visit its key. Double-click to add or remove a key. The last key is protected.\n\n"
                                            "Each thumbnail covers several frames. Use the ruler or the left and right arrows to reach an exact frame.");
                                });
        }

        void selectRow (int row)
        {
            if (row < 0 || row >= (int) rows_.size())
                return;

            selGroup_ = rows_[(size_t) row].group;
            selComp_ = rows_[(size_t) row].component;
            version_ = -1;
            shownFrame_ = -1;
            syncFromEngine();
            published_.clear();
            repaint();
        }

        // ---- hit testing ----------------------------------------------------
        bool rulerHit (juce::Point<int> p) const
        {
            return frames_ > 1 && rulerR_.contains (p) && p.x >= gridR_.getX();
        }

        int rulerFrame (juce::Point<int> p) const
        {
            const auto axis = gridR_.reduced (20, 0);
            const float units = (float) (kMaxFrames - 1) / juce::jmax (1, axis.getWidth());
            const float pos = (p.x - axis.getX()) * units;
            int result = juce::roundToInt (pos);
            // Snap only within the key markers. The lower ticks keep single-frame precision.
            if (p.y >= rulerR_.getY() && p.y < rulerR_.getY() + 12)
            {
                float best = 4.0f * units;
                for (int key : keyframeFrames_)
                    if (std::abs (key - pos) < best)
                    {
                        best = std::abs (key - pos);
                        result = key;
                    }
            }
            return juce::jlimit (0, juce::jmax (0, frames_ - 1), result);
        }

        int rowAt (juce::Point<int> p) const
        {
            for (int i = 0; i < visibleRows_; ++i)
                if (rowRect (i).contains (p))
                    return i + firstRow_;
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
                case kSeg2D: case kSegSplit: case kSeg3D:
                    preferredView_ = view_ = segmentRects_[(size_t) seg].first - kSeg2D;
                    resized();
                    break;
                case kSegZoom1:  zoom_ = 1;  break;
                case kSegZoom4:  zoom_ = 4;  break;
                case kSegZoom16: zoom_ = 16; break;
                case kSegNorm:   setNormalize (! normalizeOn()); break;
                default: return;
            }

            hoverSeg_ = -1;
            repaint();
        }

        enum Segment { kSegPower = 0, kSegLinear, kSegZoom1, kSegZoom4, kSegZoom16, kSegNorm, kSeg2D, kSegSplit, kSeg3D };

        // ---- the table's own normalisation ----------------------------------
        //  WavetableCreator scales the whole table by 2 / max_span at the end of
        //  every full render (postRender -> Wavetable::postProcess), and it
        //  starts on. Nothing in the interface said so, so whatever height the
        //  hand drew came back at a different one on release, with no way to ask
        //  for the amplitude that was actually drawn.
        //
        //  `full_normalize_` is read and written straight from the creator rather
        //  than mirrored here: a table that arrived with it already off has to
        //  show that, and a copy would drift the first time one is loaded.
        bool normalizeOn() const
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_);
            return creator == nullptr || creator->getFullNormalize();
        }

        void setNormalize (bool on)
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_);
            if (creator == nullptr || creator->getFullNormalize() == on)
                return;

            beginStroke();
            creator->setFullNormalize (on);

            // The scaling happens inside the render, never in the keyframes:
            // postProcess touches only the table's own copy, so the shape the
            // hand wrote is still there at its drawn height. That is what makes
            // flipping this lossless in either direction. It does rescale every
            // frame, so the whole grid is re-read with the curve.
            creator->render();

            refreshFramePreview (true, true);
            finishStroke();
            published_.clear();     // norm rides on the wtedit line
            repaint();
        }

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
            if (writeNotice_.isNotEmpty())
            {
                g.setFont (osui::labelFont (12.0f));
                g.setColour (kHeadingText);
                g.drawFittedText (writeNotice_, pillR_.reduced (8, 0), juce::Justification::centred, 1);
            }
            else
            {
                g.setFont (osui::valueFont (12.0f));
                g.setColour (tableName_.isEmpty() ? kOffText : kHeadingText);
                g.drawText (tableName_.isEmpty() ? juce::String ("NO TABLE") : tableName_,
                            pillR_.reduced (14, 0), juce::Justification::centred, true);
            }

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
                                                     headerR_.getCentreY() - 2, getWidth() < 900 ? 38 : 100, 4);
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

            const int segY = headerR_.getY() + 2;
            constexpr int kSegH = 18;
            int cursor = headerR_.getRight() - 30;

            auto push = [&] (int id, int width, const juce::String& label)
            {
                const juce::Rectangle<int> rect { cursor - width, segY, width, kSegH };
                cursor = rect.getX() - 4;
                segmentRects_.emplace_back (id, rect);
                drawSegment (g, rect, label, segmentOn (id));
            };

            if (view_ != 2)
            {
                push (kSegZoom16, 30, "16x");
                push (kSegZoom4, 30, "4x");
                push (kSegZoom1, 30, "1x");
            }
            else
                cursor -= 102; // Keep the view selector stationary.
            cursor -= 4;
            push (kSegLinear, 54, "LINEAR");
            push (kSegPower, 54, "POWER");

            // A group of its own: the two clusters to the right are views of the
            // spectrum and the zoom, while this one changes what a stroke is
            // stored as. Grouped next to them because it is the same domain -
            // amplitude - and it has to be visible while drawing, which is the
            // whole point of showing it at all.
            cursor -= 4;
            push (kSegNorm, 46, "NORM");
            if (frames_ > 1)
            {
                cursor -= 6;
                push (kSeg3D, 32, "3D");
                push (kSegSplit, 52, "2D + 3D");
                push (kSeg2D, 32, "2D");
            }

            if (cursor > track.getRight() + 85 && blendState_ > 0)
            {
                g.setFont (osui::labelFont (10.0f));
                g.setColour (blendState_ == 3 ? kAccentOsc.base : kOffText);
                const juce::String status = blendState_ == 1 ? juce::String ("SPECTRAL MORPH") :
                    blendState_ == 2 ? juce::String ("ONE FRAME") :
                    "PLAY FRAME  " + juce::String (1.0 + playbackHundredths_ / 100.0, 2);
                g.drawText (status, track.getRight() + 12, headerR_.getY(),
                            cursor - track.getRight() - 16, headerR_.getHeight(),
                            juce::Justification::centredLeft, false);
            }
        }

        bool segmentOn (int id) const
        {
            switch (id)
            {
                case kSeg2D: case kSegSplit: case kSeg3D: return view_ == id - kSeg2D;
                case kSegPower:  return ampPowerScale_;
                case kSegLinear: return ! ampPowerScale_;
                case kSegZoom1:  return zoom_ == 1;
                case kSegZoom4:  return zoom_ == 4;
                case kSegZoom16: return zoom_ == 16;
                case kSegNorm:   return normalizeOn();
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
            g.setColour (on || hot ? kAccentOsc.base.withAlpha (0.85f) : kBody);
            g.drawRoundedRectangle (rect.toFloat().reduced (0.5f), 2.0f, 0.8f);
            g.setFont (osui::labelFont (11.5f));
            g.setColour (on || hot ? kHeadingText : kBodyText);
            g.drawText (label, rect, juce::Justification::centred, false);
        }

        // ---- painting: the waveform ----------------------------------------
        void beginStroke()
        {
            if (! stroke_) { proc_.beginUndoGesture(); stroke_ = true; }
        }

        void finishStroke()
        {
            if (stroke_) { stroke_ = false; proc_.endUndoGesture(); }
        }

        // Picking and rendering share the same depth projection.
        float stackLevel (float t) const
        {
            return stackR_.getY() + stackR_.getHeight() * (0.81f - 0.62f * t);
        }

        int stackFrameAt (int y) const
        {
            const float t = (stackLevel (0) - y) / juce::jmax (1.0f, stackLevel (0) - stackLevel (1));
            return juce::roundToInt (juce::jlimit (0.0f, 1.0f, t) * (frames_ - 1));
        }

        void scrubStack (int y)
        {
            if (frames_ < 2 || stackR_.isEmpty()) return;
            const int next = stackFrameAt (y);
            if (frame_ != next) writeFrame (next);
        }

        void paintStack (juce::Graphics& g)
        {
            if (stackR_.isEmpty() || frames_ < 2 || layers_.size() < 2) return;
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (stackR_);
            auto r = stackR_.toFloat();
            g.setColour (kPlotBg);
            g.fillRoundedRectangle (r, 4.0f);
            auto layer = [&] (juce::Graphics& ink, const auto& points, float t, bool current)
            {
                if (points.size() < 2) return;
                const float x = r.getX() + r.getWidth() * (0.043f + 0.106f * t);
                const float width = r.getWidth() * (0.84f - t * 0.055f);
                const float y = stackLevel (t);
                const float gain = r.getHeight() * (0.148f - 0.012f * t);
                // Keep every sample of the selected frame, including hard jumps.
                juce::Path path;
                path.startNewSubPath (x, y - points.front() * gain);
                for (size_t j = 1; j < points.size(); ++j)
                    path.lineTo (x + width * (float) j / (float) (points.size() - 1),
                                 y - points[j] * gain);
                auto face = path;
                const float bottom = current ? y : r.getBottom();
                face.lineTo (x + width, bottom);
                face.lineTo (x, bottom);
                face.closeSubPath();
                if (! current)
                {
                    // Opaque ridges mask the lower edges of more distant frames.
                    const juce::Colour paper = kPlotBg;
                    const auto tint = paper.interpolatedWith (kAccentOsc.base, 0.145f - 0.092f * t);
                    ink.setGradientFill (juce::ColourGradient (tint, x, y - gain,
                                                               paper, x, y + gain * 1.26f, false));
                    ink.fillPath (face);
                    ink.setColour (kAccentOsc.base.withAlpha (0.235f - 0.136f * t));
                    ink.strokePath (path, juce::PathStrokeType (0.9f, juce::PathStrokeType::beveled));
                    return;
                }
                ink.setColour (kAccentOsc.base.withAlpha (0.12f));
                ink.fillPath (face);
                ink.setColour (kPlotBg.withAlpha (0.88f));
                ink.strokePath (path, juce::PathStrokeType (4.1f, juce::PathStrokeType::beveled));
                ink.setColour (kAccentOsc.base);
                ink.strokePath (path, juce::PathStrokeType (2.05f, juce::PathStrokeType::beveled));
            };

            // Only the selected slice changes while scrubbing.
            const float scale = juce::jlimit (1.0f, 3.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
            if (stackImage_.isNull() || stackBounds_ != stackR_ || stackScale_ != scale
                || stackInk_ != kAccentOsc.base || stackPaper_ != kPlotBg)
            {
                stackBounds_ = stackR_;
                stackScale_ = scale;
                stackInk_ = kAccentOsc.base;
                stackPaper_ = kPlotBg;
                stackImage_ = juce::Image (juce::Image::ARGB, (int) std::ceil (r.getWidth() * scale),
                                           (int) std::ceil (r.getHeight() * scale), true);
                juce::Graphics bg (stackImage_);
                bg.addTransform (juce::AffineTransform::translation (-r.getX(), -r.getY()).scaled (scale));
                const int slices = juce::jmin ((int) layers_.size(),
                                               juce::jlimit (7, 17, juce::roundToInt (r.getHeight() / 21.0f)));
                for (int j = slices - 1; j >= 0; --j)
                {
                    const int i = juce::roundToInt ((float) j * (layers_.size() - 1) / (slices - 1));
                    const int pos = juce::roundToInt ((float) i * (frames_ - 1) / (layers_.size() - 1));
                    layer (bg, layers_[(size_t) i], (float) pos / (frames_ - 1), false);
                }
            }
            g.drawImageTransformed (stackImage_, juce::AffineTransform::scale (1.0f / scale)
                                                    .translated (r.getX(), r.getY()));
            const float depth = (float) frame_ / (frames_ - 1);
            layer (g, output_, depth, true);
            const float edge = r.getRight() - 7.0f;
            g.setColour (kAccentOsc.base.withAlpha (0.18f));
            g.drawVerticalLine (juce::roundToInt (edge), stackLevel (1), stackLevel (0));
            g.setColour (kAccentOsc.base);
            g.fillRoundedRectangle (edge - 3.5f, stackLevel (depth) - 1.25f, 7, 2.5f, 1.25f);
            // The ruler already shows the active frame.
            if (stackHover_ >= 0 && stackHover_ < frames_ && stackHover_ != frame_)
            {
                g.setColour (kBodyText);
                g.drawHorizontalLine (juce::roundToInt (stackLevel ((float) stackHover_ / (frames_ - 1))),
                                      edge - 4, edge + 3);
                g.setFont (osui::labelFont (11.5f));
                g.drawText ("Frame " + juce::String (stackHover_ + 1), stackR_.reduced (9, 3),
                            juce::Justification::bottomRight, false);
            }
        }

        bool outputDiffers() const
        {
            if (wave_.size() != output_.size() || wave_.empty()) return false;
            const float threshold = 2.0f / juce::jmax (1, plotR_.getHeight() * zoom_);
            for (size_t i = 0; i < wave_.size(); ++i)
                if (std::abs (wave_[i] - output_[i]) > threshold) return true;
            return false;
        }

        void paintWaveform (juce::Graphics& g)
        {
            const auto area = plotR_.toFloat();
            if (! area.isEmpty())
            {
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

                    // A column whose every sample is past the +-1 clamp lands on the
                    // plot edge - and the edge is exactly where this drawing has
                    // nothing to show: the envelope collapses to zero height, so the
                    // fill covers no pixels, and the 1.2px stroke sits in the ring
                    // reduceClipRegion(reduced(1)) below removes. The run then draws
                    // nowhere at all and the picture reads as a broken trace rather
                    // than as an excursion past full scale. Measured 2026-10-25: a
                    // drag taken below the plot (waveValueAt clamps to exactly -1)
                    // left a 303px band with no fill and no stroke, and the same
                    // shape appeared in the user's own scribble.
                    //
                    // So a fully pinned column is pulled just inside instead: the
                    // run still draws as a line held against the edge, which is what
                    // "past full scale" looks like on a scope. Columns that straddle
                    // the range are left alone - their own envelope still has an
                    // in-range part, and clamping that part would be a lie.
                    //
                    // 3px, not 1: the clip below is `reduced(1)`, so a vertex on the
                    // edge minus one still has half its 1.2px stroke shaved off. The
                    // inset has to clear the clip ring *and* the stroke's own radius.
                    const float pinned = 1.0f - 3.0f / juce::jmax (4.0f, half);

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

                        float t = juce::jlimit (-1.0f, 1.0f, hi * gain);
                        float b = juce::jlimit (-1.0f, 1.0f, lo * gain);

                        if (t >= 1.0f && b >= 1.0f)
                            t = b = pinned;
                        else if (t <= -1.0f && b <= -1.0f)
                            t = b = -pinned;

                        top[(size_t) x] = t;
                        bottom[(size_t) x] = b;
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
                    juce::Path wash;
                    const float zero = area.getCentreY();
                    wash.startNewSubPath (area.getX(), zero);
                    for (int x = 0; x < columns; ++x)
                        wash.lineTo (area.getX() + x, zero - (top[(size_t) x] + bottom[(size_t) x]) * half * 0.5f);
                    wash.lineTo (area.getRight(), zero);
                    wash.closeSubPath();
                    g.setColour (kAccentOsc.base.withAlpha (0.10f));
                    g.fillPath (wash);
                    if (outputDiffers())
                    {
                        juce::Path output, dotted;
                        for (int x = 0; x < columns; ++x)
                        {
                            const float y = zero - output_[(size_t) x * output_.size() / columns] * half * gain;
                            if (x == 0) output.startNewSubPath (area.getX(), y);
                            else output.lineTo (area.getX() + x, y);
                        }
                        const float dash[] = { 5.0f, 4.0f };
                        juce::PathStrokeType (1.4f).createDashedStroke (dotted, output, dash, 2);
                        g.setColour (kHeadingText.withAlpha (0.56f));
                        g.fillPath (dotted);
                    }
                    juce::ColourGradient fill (kAccentOsc.base.withAlpha (0.30f),
                                               area.getCentreX(), area.getY(),
                                               kAccentOsc.tip.withAlpha (0.10f),
                                               area.getCentreX(), area.getBottom(), false);
                    g.setGradientFill (fill);
                    g.fillPath (shape);
                    g.setColour (kAccentOsc.base);
                    g.strokePath (shape, juce::PathStrokeType (1.55f, juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
                    if (paintIndex_ >= 0 && count > 1)
                    {
                        const float x = area.getX() + area.getWidth() * paintIndex_ / (count - 1);
                        const float y = area.getCentreY() - half * gain * wave_[(size_t) paintIndex_];
                        g.setColour (kAccentOsc.base.withAlpha (0.4f));
                        g.drawVerticalLine (juce::roundToInt (x), area.getY(), area.getBottom());
                        g.setColour (kPlotBg);
                        g.fillEllipse (x - 4, y - 4, 8, 8);
                        g.setColour (kAccentOsc.base);
                        g.drawEllipse (x - 4, y - 4, 8, 8, 1.7f);
                    }
                    g.restoreState();
                }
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
                g.setColour (ostheme::inkOn (kAccentOsc.base, juce::Colours::white, 0.85f));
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
            if (! plotR_.isEmpty() && editKeyframe() != nullptr)
            {
                g.setColour (kAccentOsc.base.withAlpha (0.75f));
                g.drawRoundedRectangle (area.reduced (0.5f), 3.0f, 1.0f);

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
                g.drawText ("Select a component",
                            contextR_.reduced (20, 0), juce::Justification::centredLeft, false);
                return;
            }

            const auto accent = row->isSource ? kAccentOsc.base : kAccentOsc.tip;

            g.setColour (accent);
            g.fillRoundedRectangle (juce::Rectangle<float> ((float) contextR_.getX() + 20.0f,
                                                            (float) contextR_.getY() + 12.0f,
                                                            8.0f, 8.0f), 1.0f);

            g.setFont (osui::valueFont (13.0f));
            g.setColour (kHeadingText);
            g.drawText (row->name, 34, contextR_.getY() + 5, panel_.isVisible() ? 170 : (tools_.isVisible() ? 188 : 310), 22,
                        juce::Justification::centredLeft, true);
            juce::String facts = "Group " + juce::String (row->group + 1)
                + "    /    " + juce::String (row->keyframes) + (row->keyframes == 1 ? " key" : " keys");
            if (auto* component = componentFor (*row))
                facts += "    /    " + interpolationName (component->getInterpolationStyle());
            g.setFont (osui::labelFont (11.5f));
            g.setColour (kBodyText);
            g.drawText (facts, 34, contextR_.getY() + 25, 188, 17, juce::Justification::centredLeft);
            if (panel_.isVisible())
            {
                g.setColour (kAccentOsc.base);
                g.setFont (valueFont (11.0f));
                g.drawText ("EDIT FRAME  " + juce::String (panel_.editingFrame()), 34, contextR_.getY() + 43,
                            168, 18, juce::Justification::centredLeft);
                return;
            }
            if (auto* key = editKeyframe())
            {
                const auto rect = contextR_.withTrimmedLeft (330).withTrimmedRight (230);
                const bool exact = key->position() == frame_;
                juce::String hint;
                if (paintIndex_ >= 0 || barDragPanel_ >= 0)
                    hint = normalizeOn() ? "Release to normalize the table" : "Release to update the table";
                else if (hoverFrame_ >= 0 && hoverFrame_ < frames_)
                    hint = "Go to frame " + juce::String (hoverFrame_ + 1);
                else if (hoverCell_ >= 0)
                {
                    const bool marked = isKeyframeCell (hoverCell_);
                    const int pos = marked ? gridFrame (hoverCell_, frames_) : positionForCell (hoverCell_);
                    hint = "Frame " + juce::String (pos + 1) + "   /   "
                        + (marked ? (row->keyframes == 1 ? "Last key protected" : "Double-click to remove key")
                                  : "Double-click to add key");
                }
                else if (! exact)
                    hint = "Add Key to edit frame " + juce::String (frame_ + 1) + " separately";
                g.setFont (osui::valueFont (13.0f));
                g.setColour (kAccentOsc.base);
                g.drawText ("EDIT FRAME  " + juce::String (key->position() + 1)
                         + "     /     KEY  " + juce::String (editKeyframeIndex() + 1) + " OF "
                         + juce::String (row->keyframes), rect,
                            juce::Justification::centred);
                if (hint.isNotEmpty())
                {
                    g.setFont (osui::labelFont (12.0f));
                    g.setColour (kBodyText);
                    g.drawText (hint, rect.withTrimmedTop (43), juce::Justification::centred);
                }
                if (barHoverPanel_ >= 0 || barDragPanel_ >= 0 || (view_ != 2 && outputDiffers()))
                {
                    g.setColour (kBodyText);
                    g.setFont (osui::labelFont (11.5f));
                    g.drawText (barHoverPanel_ >= 0 || barDragPanel_ >= 0 ? "Right-click for tools"
                                : "Solid source   /   Dashed output",
                                34, contextR_.getY() + 42, 188, 18, juce::Justification::centredLeft);
                }
            }
            else
                g.drawText ("Output preview", contextR_.withTrimmedLeft (350).withTrimmedRight (20),
                            juce::Justification::centredRight);
        }

        WavetableComponent* componentFor (const Row& row) const
        {
            auto* creator = proc_.engine().getWavetableCreator (osc_);
            auto* group = creator && row.group >= 0 && row.group < creator->numGroups() ? creator->getGroup (row.group) : nullptr;
            return group && row.component >= 0 && row.component < group->numComponents() ? group->getComponent (row.component) : nullptr;
        }

        // The component a grid click acts on. `selectedWaveSource()` below asks
        // the narrower question the canvas asks - "can a waveform be drawn into
        // this" - and answers no for a modifier. Keyframes are not narrow like
        // that: every component in the chain carries its own, and Vital's
        // organizer creates and removes them on whichever row the pointer is in
        // (wavetable_organizer.cpp's createKeyframeAtPosition). This page has one
        // selection for both jobs, so it is the row the list says is current.
        WavetableComponent* selectedComponent() const
        {
            const Row* row = selected();
            return row != nullptr ? componentFor (*row) : nullptr;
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

            refreshFramePreview (true);
            repaint();
        }

        // ---- what every write ends with --------------------------------------
        //  The picture has to follow the write, not the next poll.
        //
        //  paintWaveform() draws the member `wave_`, and syncFromEngine() only
        //  refills that when the frame NUMBER moves. Neither a drag on the canvas
        //  nor one on the spectra moves it, so before this the canvas kept
        //  redrawing the curve from before the gesture - the edit only appeared on
        //  release, where mouseUp() parks shownFrame_ at -1 and hands the read to
        //  the next poll. That is the defect erra reported as "the curve does not
        //  follow the drag".
        //
        //  `rebuildBars` is false for a spectrum edit: those two panels are the
        //  edit rather than a read-out of it. See applyBarsToFrame.
        //
        //  `wholeTable` says the caller just ran a FULL render, which re-derives
        //  every frame and (with full normalize on) rescales all of them - so
        //  every thumbnail is stale, not only this frame's. A drag's per-event
        //  single-frame render passes false, and only the cell under the hand is
        //  re-read. See refreshThumbForFrame for why the version cache cannot
        //  cover either case.
        void refreshFramePreview (bool rebuildBars, bool wholeTable = false)
        {
            auto* table = proc_.engine().getWavetable (osc_);
            if (table == nullptr)
                return;

            const int shown = juce::jmax (0, shownFrame_ >= 0 ? shownFrame_ : frame_);
            readFrame (table, shown);
            if (rebuildBars)
                rebuildSpectra();

            if (wholeTable)
                rebuildFrameData (table, frames_);
            else
                refreshThumbForFrame (shown);

            shownFrame_ = shown;   // this pass has read it, so the poll need not
        }

        // ---- the two spectra are an editor, not a read-out --------------------
        //
        //  The panels were drawn from a transform of the frame and that was all: a
        //  press on them fell through to nothing. Vital carries both readings in
        //  the same program - its whole-page editor draws the pair with a plain
        //  BarRenderer (wavetable_edit_section.cpp:141,145) while the wave-source
        //  overlay puts a BarEditor behind the same two pictures
        //  (wave_source_overlay.h:74,75) - and it is the editable one that earns
        //  the space, so this page follows the overlay.
        //
        //  The round trip is Vital's too (wave_source_overlay.cpp:194-220), and it
        //  runs through WaveFrame's own transforms: bars -> polar(amplitude,
        //  phase) -> toTimeDomain() -> normalize() -> toFrequencyDomain(). The one
        //  deliberate difference is that the bars are NOT re-read from the engine
        //  afterwards. The write is a relative shape times whatever normalize()
        //  applied, so re-deriving the picture would replace the shape the hand
        //  drew with the same shape scaled by a constant - which reads as "every
        //  bar jumped" rather than as the edit the user made.

        // Where bar `i` starts, in bins. One place, shared with rebuildSpectra(),
        // so the write-back and the picture cannot disagree about what a bar
        // covers.
        //
        //  The axis is logarithmic - exp2(t * bits) - because that is how a
        //  spectrum is read: 1024 bins over ten octaves, the bottom of the
        //  picture worth as much room as the top. What it cannot do is *address*
        //  the bottom: 64 bars over ten octaves is 6.4 bars per octave, so the
        //  first seven bars all rounded into bin 1. Measured on the old code,
        //  bin 1 was owned by seven bars, bin 2 by five, 51 bins by two bars or
        //  more, and seven slots were byte-identical targets to their neighbour.
        //  A drag on slot 7 therefore wrote the fundamental - the same bins slot
        //  1 had just written - and no slot could ever be the seventh harmonic.
        //
        //  So the logarithmic edge is floored at one bin per bar. The bottom
        //  third becomes one bar per harmonic, the rest keeps the wide view, and
        //  every bar owns at least one bin no other bar owns.
        static int barBinEdge (int i)
        {
            if (i <= 0)
                return 1;                       // DC is neither drawn nor editable

            const double t = (double) i / (double) kNumBars;
            const int logEdge = juce::roundToInt (
                std::exp2 (t * (vital::WaveFrame::kWaveformBits - 1)));
            //  i + 1, not i: bar 0 owns bin 1 (the fundamental), so the floor has
            //  to be one bin further along or bar 1 and bar 2 both land on bin 1 -
            //  the same collision, one slot over.
            //
            //  kSpectrumBins is a legal *edge* (one past the last bin) even though
            //  it is not a legal bin - the caller subtracts one before using it as
            //  an inclusive end, which is what keeps the last bin in the picture.
            return juce::jlimit (1, kSpectrumBins, juce::jmax (i + 1, logEdge));
        }

        static void barBinRange (int i, int& from, int& to)
        {
            from = barBinEdge (i);
            //  Half-open, i.e. bar i stops one bin short of where bar i+1 starts.
            //  Both ends used to be closed and both were computed from the same
            //  exp2, so every neighbouring pair shared its boundary bin - two
            //  bars, one target, and the later write won.
            to = juce::jmax (from, juce::jlimit (0, kSpectrumBins - 1, barBinEdge (i + 1) - 1));
        }

        //  The display's 3 dB/octave tilt: a harmonic series falls off as 1/n, and
        //  without the compensation every picture of a bright wave reads as a
        //  slope with all its detail crushed into the left edge.
        //
        //  It is a property of the *bin* the bar stands for - log2 of that bin is
        //  the number of octaves above the fundamental - and not of the bar's
        //  position on the axis. Those two agreed while the axis was pure
        //  logarithm and stopped agreeing the moment the bottom became linear,
        //  where a position-based tilt would hand the bottom third up to 16 dB it
        //  has not earned.
        static float barTiltDb (int i)
        {
            return kSpectrumDbPerOctave * std::log2 ((float) barBinEdge (i));
        }

        // A bar's height back to a linear bin amplitude: exactly the inverse of
        // the mapping rebuildSpectra() draws with (magnitudeToDb is 20*log10, so
        // this is 10^(db/20)).
        static float barToAmplitude (int i, float bar)
        {
            const float db = bar * kSpectrumDbRange + kSpectrumMinDb - barTiltDb (i);
            return std::pow (10.0f, db * 0.05f) * (float) kSpectrumBins;
        }

        void applyBarsToFrame (vital::WaveFrame* frame)
        {
            if (frame == nullptr || (int) ampBars_.size() < kNumBars
                || (int) phaseBars_.size() < kNumBars)
                return;

            for (int i = 0; i < kNumBars; ++i)
            {
                int from = 0, to = 0;
                barBinRange (i, from, to);

                const float amplitude = barToAmplitude (i, ampBars_[(size_t) i]);
                const float phase = juce::MathConstants<float>::pi * phaseBars_[(size_t) i];
                const std::complex<float> value = std::polar (amplitude, phase);

                for (int b = from; b <= to; ++b)
                    frame->frequency_domain[b] = value;
            }

            frame->toTimeDomain();
            // Only ever shrinks: WaveFrame::normalize divides by max(1, peak).
            frame->normalize();
            frame->toFrequencyDomain();
        }

        // Which bar of a spectrum panel x lands on, and what height y means. Both
        // are the picture's own arithmetic read backwards, per panel, because the
        // two are drawn about different baselines.
        int barAt (juce::Rectangle<int> panel, int x) const
        {
            const float x0 = (float) panel.getX() + kSpectrumPadX;
            const float slot = ((float) panel.getRight() - kSpectrumPadX - x0) / (float) kNumBars;
            if (slot <= 0.0f)
                return -1;
            return juce::jlimit (0, kNumBars - 1, (int) std::floor (((float) x - x0) / slot));
        }

        float barValueAt (juce::Rectangle<int> panel, int y, bool phase) const
        {
            if (phase)
                return juce::jlimit (-1.0f, 1.0f,
                                     ((float) panel.getCentreY() + 4.0f - (float) y) / kSpectrumPhaseH);

            const float t = juce::jlimit (0.0f, 1.0f,
                                          ((float) panel.getBottom() - 8.0f - (float) y) / kSpectrumAmpH);
            // The picture spends the power scale on the way to the screen, so the
            // value behind a bar is the height squared. Undoing that here is what
            // keeps a drag landing under the pointer instead of drifting towards
            // the bottom as the bar gets louder.
            return ampPowerScale_ ? t * t : t;
        }

        // One span of bars, filled by slope between the two ends - the same
        // gesture paintTo() gives the waveform, and the same one Vital's
        // BarEditor::changeValues() gives a spectrum.
        void paintSpectrumTo (bool phase, int from, int to, float fromValue, float toValue)
        {
            auto* keyframe = editKeyframe();
            if (keyframe == nullptr)
                return;

            auto& bars = phase ? phaseBars_ : ampBars_;
            if (bars.empty())
                return;

            const int lo = juce::jlimit (0, kNumBars - 1, juce::jmin (from, to));
            const int hi = juce::jlimit (0, kNumBars - 1, juce::jmax (from, to));
            const float vLo = (lo == from) ? fromValue : toValue;
            const float vHi = (hi == from) ? fromValue : toValue;

            // Published for the same reason paintTo() publishes its span: "the
            // drag never arrived" and "it arrived and wrote nothing" look
            // identical from the picture alone.
            moddrag::trace ("wtbars  " + juce::String (phase ? "phase" : "amp")
                            + "  " + juce::String (lo) + " .. " + juce::String (hi)
                            + "  v " + juce::String (vLo, 4) + " -> " + juce::String (vHi, 4));

            for (int i = lo; i <= hi; ++i)
            {
                const float t = (hi > lo) ? (float) (i - lo) / (float) (hi - lo) : 0.0f;
                bars[(size_t) i] = vLo + (vHi - vLo) * t;
            }

            applyBarsToFrame (keyframe->wave_frame());

            if (auto* creator = proc_.engine().getWavetableCreator (osc_); creator != nullptr)
                creator->render (juce::jmax (0, shownFrame_ >= 0 ? shownFrame_ : frame_));

            refreshFramePreview (false);   // the curve follows; the bars ARE the edit
            repaint();
        }

        // What a right-click on a spectrum offers: Vital's own BarEditor menu
        // (bar_editor.cpp), with its names and its meanings. Clear is the
        // spectrum's zero rather than silence - the table re-normalises on render,
        // the same note applyWaveCommand() carries for the canvas.
        void showSpectrumMenu (bool phase, juce::Point<int> screenAt)
        {
            juce::PopupMenu menu;
            const int pivot = juce::jlimit (0, kNumBars - 1, barHover_);
            auto* key = editKeyframe();
            if (! key) return;
            menu.addSectionHeader ((phase ? juce::String ("Phase") : juce::String ("Amplitude"))
                                   + "   /   Frame " + juce::String (key->position() + 1)
                                   + "   /   Bar " + juce::String (pivot + 1));
            menu.addItem (1, "Clear all bars");
            menu.addItem (2, "Clear bars to the left", pivot > 0);
            menu.addItem (3, "Clear bars to the right", pivot < kNumBars - 1);
            menu.addItem (4, "Clear bars 2, 4, 6...");
            menu.addItem (5, "Clear bars 1, 3, 5...");
            menu.addSeparator();
            menu.addItem (6, "Randomize all bars");
            showEditMenu (menu, screenAt, [this, phase, pivot, pos = key->position()] (int result)
            {
                if (auto* target = editKeyframe(); target && target->position() == pos)
                    applySpectrumCommand (phase, result, pivot);
            });
        }

        void applySpectrumCommand (bool phase, int command, int pivot)
        {
            auto* keyframe = editKeyframe();
            if (keyframe == nullptr)
                return;

            auto& bars = phase ? phaseBars_ : ampBars_;
            if (bars.empty())
                return;

            const int n = (int) bars.size();
            const float zero = 0.0f;   // amplitude 0 / phase 0 - each axis's own zero
            auto fill = [&bars, n] (int from, int to, float value)
            {
                for (int i = juce::jmax (0, from); i <= juce::jmin (n - 1, to); ++i)
                    bars[(size_t) i] = value;
            };

            switch (command)
            {
                case 1: fill (0, n - 1, zero); break;
                case 2: fill (0, pivot - 1, zero); break;
                case 3: fill (pivot + 1, n - 1, zero); break;
                case 4: for (int i = 1; i < n; i += 2) bars[(size_t) i] = zero; break;
                case 5: for (int i = 0; i < n; i += 2) bars[(size_t) i] = zero; break;
                case 6:
                    //  Every bar, including bar 0. Vital's own randomize() opens
                    //  with setY(0, -1) to keep the DC bin out of it
                    //  (bar_editor.cpp), and this copied that - but on this axis
                    //  bar 0 is bin 1, the fundamental, while DC is bin 0 and is
                    //  not on the axis at all. The line it inherited was zeroing
                    //  the one harmonic that carries the note.
                    for (int i = 0; i < n; ++i)
                        bars[(size_t) i] = phase ? (random_.nextFloat() * 2.0f - 1.0f)
                                                 : random_.nextFloat();
                    break;
                default: return;
            }

            beginStroke();
            applyBarsToFrame (keyframe->wave_frame());

            if (auto* creator = proc_.engine().getWavetableCreator (osc_); creator != nullptr)
                creator->render();

            refreshFramePreview (false, true);
            finishStroke();
            repaint();
        }

        void showWaveMenu (juce::Point<int> screenAt)
        {
            juce::PopupMenu menu;
            auto* key = editKeyframe();
            if (! key) return;
            menu.addSectionHeader ("Waveform   /   Frame " + juce::String (key->position() + 1));
            menu.addItem (1, "Clear waveform");
            menu.addItem (2, "Flip vertical");
            menu.addItem (3, "Flip horizontal");
            menu.addSeparator();
            menu.addItem (4, "Drawing help");

            showEditMenu (menu, screenAt,
                                [this, pos = key->position()] (int result)
                                {
                                    if (result == 0)
                                        return;

                                    if (result == 4)
                                    {
                                        juce::AlertWindow::showMessageBoxAsync (
                                            juce::MessageBoxIconType::InfoIcon,
                                            "Wave source canvas",
                                            "Drag in 2D to draw on the nearest source key. Use Add Key to edit an intermediate frame separately.\n\n"
                                            "The dashed line shows the processed output when it differs from the source. "
                                            "NORM rescales the table on release. Use Undo to restore the previous edit.");
                                        return;
                                    }

                                    if (auto* target = editKeyframe(); target && target->position() == pos)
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

            beginStroke();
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
                finishStroke(); return;
            }

            frame->toFrequencyDomain();

            if (auto* creator = proc_.engine().getWavetableCreator (osc_); creator != nullptr)
                creator->render();

            refreshFramePreview (true, true);
            finishStroke();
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

            g.setFont (osui::labelFont (11.0f));
            g.setColour (kOffText);
            g.drawText (phase ? "PHASE" : "AMPLITUDE",
                        panel.getX() + 10, panel.getY(), 160, 16,
                        juce::Justification::centredLeft, false);

            // Both panels use the same harmonic range. A bar can span many bins.
            const int selectedBar = barDragPanel_ >= 0 ? barDragIndex_ : barHover_;
            juce::String info = phase ? "Degrees" : (ampPowerScale_ ? "Power scale" : "Linear scale");
            if (panel.getWidth() >= 440)
                info = "H1 - H" + juce::String (kSpectrumBins - 1) + "    /    " + info;
            if (selectedBar >= 0 && selectedBar < (int) ampBars_.size() && selectedBar < (int) phaseBars_.size())
            {
                int first, last;
                barBinRange (selectedBar, first, last);
                info = "Bar " + juce::String (selectedBar + 1) + "    /    H" + juce::String (first);
                if (last != first) info += "-" + juce::String (last);
                const size_t i = (size_t) selectedBar;
                if (phase)
                    info += "    " + juce::String (phaseBars_[i] * 180.0f, 1) + " deg";
                else
                {
                    const float v = ampBars_[i];
                    info += juce::String (v <= 0.0f ? "   <= " : v >= 1.0f ? "   >= " : "    ")
                          + juce::String (v * kSpectrumDbRange + kSpectrumMinDb
                                         - barTiltDb (selectedBar), 1) + " dB";
                }
            }
            g.setColour (selectedBar >= 0 ? kAccentOsc.base : kOffText);
            g.drawText (info, panel.reduced (10, 0).withHeight (16), juce::Justification::centredRight, false);

            const auto& bars = phase ? phaseBars_ : ampBars_;
            if (bars.empty())
                return;

            const float x0 = area.getX() + kSpectrumPadX;
            const float x1 = area.getRight() - kSpectrumPadX;
            const float slot = (x1 - x0) / (float) kNumBars;
            const float barW = juce::jmax (1.5f, slot - kSpectrumBarGap);

            // The bar a press would land on, drawn as that slot's own column
            // rather than as a taller bar: the picture has to say what the pointer
            // is over without ever looking like a value. Same slot arithmetic
            // barAt() uses, so what lights up is exactly what a press would take.
            if (selectedBar >= 0 && selectedBar < kNumBars)
            {
                g.setColour (kAccentOsc.base.withAlpha (0.14f));
                g.fillRoundedRectangle (x0 + selectedBar * slot + kSpectrumBarGap * 0.5f,
                                        area.getY() + 14.0f, barW,
                                        juce::jmax (1.0f, area.getBottom() - 6.0f
                                                              - (area.getY() + 14.0f)), 1.0f);
            }

            if (phase)
            {
                const float cy = area.getCentreY() + 4.0f;
                g.setColour (kBody.withAlpha (0.6f));
                g.drawLine (x0, cy, x1, cy, 1.0f);

                for (int i = 0; i < kNumBars; ++i)
                {
                    const float v = bars[(size_t) i];
                    const float h = std::abs (v) * kSpectrumPhaseH;
                    if (h < 1.0f)
                        continue;
                    const float x = x0 + i * slot + kSpectrumBarGap * 0.5f;
                    // Which side of the line a bar sits on is the phase's sign,
                    // so the two directions get two colours as well as two
                    // directions: colour alone would be unreadable at 11px wide,
                    // and direction alone would be unreadable at 1px tall.
                    //
                    //  Up is positive, because that is what the drag says:
                    //  barValueAt() reads (centre - y), so pulling the pointer up
                    //  raises the number. Drawn the other way round - positive
                    //  downward - the bar grew away from the hand that was setting
                    //  it, which is the one thing a direct-manipulation surface
                    //  must never do.
                    g.setColour ((v > 0.0f ? kAccentOsc.tip : kAccentOsc.tip.darker (0.35f))
                                     .withAlpha (0.62f));
                    g.fillRoundedRectangle (v > 0.0f ? juce::Rectangle<float> (x, cy - h, barW, h)
                                                     : juce::Rectangle<float> (x, cy, barW, h),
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
                // so a small harmonic is not a one-pixel stub. barValueAt() undoes
                // it on the way back in, which is what keeps a drag under the
                // pointer.
                const float v = ampPowerScale_ ? std::sqrt (bars[(size_t) i]) : bars[(size_t) i];
                const float h = v * kSpectrumAmpH;
                if (h < 1.0f)
                    continue;
                g.setColour (kAccentOsc.base.withAlpha (0.82f));
                g.fillRoundedRectangle (x0 + i * slot + kSpectrumBarGap * 0.5f, base - h, barW, h, 1.0f);
            }
        }

        // ---- painting: the frame axis, top half -----------------------------
        void paintRuler (juce::Graphics& g)
        {
            g.setColour (kPageBg);
            g.fillRect (rulerR_);
            g.setColour (kBody.withAlpha (0.35f));
            g.fillRect (rulerR_.getX(), rulerR_.getY(), rulerR_.getWidth(), 1);

            g.setFont (osui::labelFont (11.0f));
            g.setColour (kBodyText);
            g.drawText ("COMPONENTS", rulerR_.getX() + 10, rulerR_.getY(), 80, rulerR_.getHeight(),
                        juce::Justification::centredLeft, false);
            g.setColour (kHeadingText);
            g.drawText (juce::String ((int) rows_.size()),
                        rulerR_.getX() + 92, rulerR_.getY(), 30, rulerR_.getHeight(),
                        juce::Justification::centredLeft, false);
            g.setColour (kOffText);
            g.drawText (juce::String ((int) keyframeFrames_.size()) + (keyframeFrames_.size() == 1 ? " KEYFRAME" : " KEYFRAMES"),
                        rulerR_.getX() + 120, rulerR_.getY(), 130, rulerR_.getHeight(),
                        juce::Justification::centredRight, false);

            // A continuous position ruler above a wrapped grid. The same
            // column in two different rows represents two different frames.
            const float y1 = (float) rulerR_.getBottom();
            const auto axis = gridR_.reduced (20, 0);
            auto axisX = [axis] (int pos)
            {
                return (float) axis.getX() + (float) axis.getWidth()
                     * (float) pos / (float) (kMaxFrames - 1);
            };
            for (int i = 0; i <= kGridCols; ++i)
            {
                const float x = axis.getX() + (float) axis.getWidth() * i / kGridCols;
                g.setColour (kBody.withAlpha (0.55f));
                g.drawLine (x, y1 - (i % 4 == 0 ? 8.0f : 4.0f), x, y1, 1.0f);
            }
            for (int pos : keyframeFrames_)
            {
                const float x = axisX (pos);
                g.setColour (kAccentOsc.tip);
                g.fillRoundedRectangle (juce::Rectangle<float> (x - 3.5f,
                                                                (float) rulerR_.getY() + 4.0f,
                                                                7.0f, 7.0f), 1.0f);
                g.setColour (kAccentOsc.tip.withAlpha (0.45f));
                g.drawLine (x, (float) rulerR_.getY() + 11.0f, x, y1, 1.0f);
            }

            if (hoverFrame_ >= 0 && hoverFrame_ < frames_ && hoverFrame_ != frame_)
            {
                g.setColour (kHeadingText.withAlpha (0.6f));
                g.drawVerticalLine (juce::roundToInt (axisX (hoverFrame_)), y1 - 18, y1);
            }
            const float x = axisX (frame_);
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
                const auto row = rows_[(size_t) (i + firstRow_)];
                const auto rect = rowRect (i);
                const bool isSelected = (row.group == selGroup_ && row.component == selComp_);
                const bool hot = (hoverRow_ == i + firstRow_);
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

                // Sources start a group. The branch identifies the processing order
                // even if scrolling places the source above the visible rows.
                const int x = rect.getX() + 12, y = rect.getCentreY();
                g.setColour (accent);
                if (row.isSource)
                    g.fillEllipse ((float) x - 3.5f, (float) y - 3.5f, 7, 7);
                else
                {
                    g.setColour (kBodyText.withAlpha (0.52f));
                    const bool more = i + firstRow_ + 1 < (int) rows_.size()
                        && rows_[(size_t) (i + firstRow_ + 1)].group == row.group;
                    g.drawVerticalLine (x, (float) rect.getY() - 1, more ? rect.getBottom() + 1.0f : y + 1.0f);
                    g.drawHorizontalLine (y, (float) x, x + 8.0f);
                }
                g.setFont (row.isSource || isSelected ? osui::valueFont (11.5f) : osui::labelFont (11.5f));
                g.setColour (isSelected ? kHeadingText : kBodyText);
                const auto prefix = row.isSource ? juce::String (row.group + 1) : juce::String (row.group + 1) + "." + juce::String (row.component);
                g.drawText (prefix + "   " + row.name, rect.getX() + 25, rect.getY(), rect.getWidth() - 72,
                            rect.getHeight(), juce::Justification::centredLeft, true);

                g.setFont (osui::labelFont (9.0f));
                g.setColour (kOffText);
                g.drawText (juce::String (row.keyframes),
                            rect.getRight() - 46, rect.getY(), 18, rect.getHeight(),
                            juce::Justification::centredRight, false);

                {
                    g.setFont (osui::valueFont (11.0f));
                    g.setColour (hot ? kBodyText : kOffText);
                    g.drawText (juce::String::fromUTF8 ("\xe2\x8b\xae"),
                                rect.getRight() - 26, rect.getY(), 20, rect.getHeight(),
                                juce::Justification::centred, false);
                }
            }

            if (! upR_.isEmpty())
            {
                const int last = firstRow_ + visibleRows_;
                auto arrow = [&] (juce::Rectangle<int> box, int direction, bool enabled) {
                    g.setColour (enabled ? kHeadingText : kOffText.withAlpha (0.45f));
                    const auto centre = box.toFloat().getCentre();
                    const float x = centre.x, y = centre.y;
                    for (float offset : { -2.5f, 2.5f })
                    {
                        const float tip = x + offset + direction * 2.0f;
                        g.drawLine (tip - direction * 4, y - 4, tip, y, 1.5f);
                        g.drawLine (tip - direction * 4, y + 4, tip, y, 1.5f);
                    }
                };
                arrow (upR_, -1, firstRow_ > 0);
                arrow (downR_, 1, last < (int) rows_.size());
                g.setFont (osui::labelFont (11.0f));
                g.setColour (kHeadingText);
                g.drawFittedText (juce::String (firstRow_ + 1) + "-" + juce::String (last)
                                  + " / " + juce::String ((int) rows_.size()),
                                  rangeR_, juce::Justification::centred, 1);
            }
            if (! addR_.isEmpty())
            {
                g.setColour (kAccentOsc.base.withAlpha (0.15f));
                g.fillRoundedRectangle (addR_.toFloat(), 4.0f);
                g.setFont (osui::labelFont (11.0f));
                g.setColour (kHeadingText);
                g.drawText (selGroup_ < 0 ? juce::String ("+ ADD SOURCE") : "+ ADD TO GROUP " + juce::String (selGroup_ + 1), addR_, juce::Justification::centred, false);
            }

            // ---- the frame grid ----------------------------------------------
            g.setColour (kWidgetBg);
            g.fillRoundedRectangle (gridR_.toFloat(), 3.0f);
            g.setColour (kBody);
            g.drawRoundedRectangle (gridR_.toFloat().reduced (0.5f), 3.0f, 1.0f);

            const int here = frames_ > 0 ? cellForPosition (frame_) : -1;

            for (int c = 0; c < kGridCells; ++c)
            {
                const auto cell = cellRect (c);
                const bool isHere = (c == here);
                const bool isKey = isKeyframeCell (c);
                const bool isHot = (hoverCell_ == c);
                // Past the end of the table: the axis keeps going to 256, but the
                // table does not, and those cells are drawn as empty rather than
                // as a frame the table does not have.
                const bool isBeyond = cellBeyondTable (c, frames_);

                g.setColour (isHot ? juce::Colour (kPlotBg).interpolatedWith (kAccentOsc.base, 0.12f) : juce::Colour (kPlotBg));
                g.fillRoundedRectangle (cell.toFloat(), 2.0f);

                if (! thumbs_.empty() && (! isBeyond || isHere || isKey))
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
                    g.setColour (kAccentOsc.base.withAlpha (isHere ? 0.85f
                                                                   : (isBeyond ? 0.22f : 0.56f)));
                    g.strokePath (shape, juce::PathStrokeType (isHere ? 1.6f : 1.0f));
                }

                g.setColour (isHere || isHot ? kAccentOsc.base
                                    : isKey ? kAccentOsc.tip
                                            : kBody.withAlpha (isBeyond ? 0.35f : 0.6f));
                g.drawRoundedRectangle (cell.toFloat().reduced (0.5f), 2.0f,
                                        isHere ? 1.6f : (isKey ? 1.0f : 0.6f));

                if (isKey)
                    g.fillRoundedRectangle ((float) cell.getX() + 1, (float) cell.getY() + 1, 6, 2.5f, 0.8f);
                if (isHere)
                {
                    g.setColour (kAccentOsc.base.withAlpha (0.10f));
                    g.fillRoundedRectangle (cell.toFloat(), 2.0f);
                }

                if (isKey)
                {
                    g.setColour (kAccentOsc.tip.withAlpha (0.8f));
                    g.fillRect (cell.getX(), cell.getY(), cell.getWidth(), 3);
                }

                // The one thing this grid can do that is not a single click - a
                // double click makes or removes a keyframe - said before the
                // click rather than only after it. A mark only appears once the
                // pointer is on the cell, so the grid stays quiet when it is not
                // being aimed at.
                if (isHot && ! isKey && ! isBeyond)
                {
                    const float cx = (float) cell.getCentreX();
                    const float cy = (float) cell.getCentreY();
                    g.setColour (kAccentOsc.tip.withAlpha (0.55f));
                    g.drawLine (cx - 3.0f, cy, cx + 3.0f, cy, 1.4f);
                    g.drawLine (cx, cy - 3.0f, cx, cy + 3.0f, 1.4f);
                }
            }
        }

        bool isKeyframeCell (int cell) const
        {
            // The selected component's keyframes, mapped to cells once in
            // rebuildRows() - paint then asks a cell, not a position, so a mark
            // and the click that removes it cannot disagree about which cell a
            // keyframe is on.
            return std::binary_search (keyframeCells_.begin(), keyframeCells_.end(), cell);
        }

        // ---- state ----------------------------------------------------------
        ErraSynthAudioProcessor& proc_;
        int osc_ = 0;
        std::string frameParam_;
        const std::string blendParam_ = "osc_" + std::to_string (osc_ + 1) + "_frame_blend";
        const std::string morphParam_ = "osc_" + std::to_string (osc_ + 1) + "_spectral_morph_type";
        wavechain::ModifierPanel panel_ {proc_, osc_};
        juce::TextButton blendButton_, undo_ { "UNDO" }, redo_ { "REDO" };
        juce::TextButton tools_ { "WAVE TOOLS" };
        bool draggingRuler_ = false;
        int hoverFrame_ = -1;
        juce::TextButton locate_ { "GO TO KEY" }, keyButton_ { "ADD KEY" };
        int preferredView_ = 1, view_ = 0;
        bool draggingStack_ = false, stroke_ = false;
        juce::Rectangle<int> stackR_, stackBounds_;
        juce::Image stackImage_;
        juce::Colour stackInk_, stackPaper_;
        float stackScale_ = 0;
        int stackHover_ = -1;
        std::vector<std::array<float, 160>> layers_;
        std::vector<float> output_;
        int blendState_ = -1, playbackHundredths_ = -1;

        juce::Rectangle<int> titleR_, headerR_, waveR_, contextR_, ampR_, phaseR_,
                             rulerR_, timelineR_, sliderR_, plotR_, listR_, gridR_,
                             closeR_, pillR_, addR_;
        std::vector<std::pair<int, juce::Rectangle<int>>> segmentRects_;

        std::vector<Row> rows_;
        std::vector<std::array<float, kThumbPoints>> thumbs_;
        std::vector<int> keyframeFrames_;
        std::vector<int> keyframeCells_;   // sorted, deduplicated - see rebuildRows
        std::vector<float> wave_;
        std::vector<float> ampBars_, phaseBars_;
        std::vector<float> fftBuffer_;

        juce::String tableName_;
        juce::String writeNotice_;
        juce::String selName_;
        juce::String published_;
        int frames_ = 0;
        int frame_ = 0;
        int version_ = -1;
        int shownFrame_ = -1;
        int lastPaintedFrame_ = -2;
        int selGroup_ = -1;
        int selComp_ = -1;
        int firstRow_ = 0;
        int historyPosition_ = -1;
        juce::Rectangle<int> upR_, rangeR_, downR_;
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

        // The spectrum drag (0 = amplitude, 1 = phase) and the bar the pointer is
        // over, or -1 for none. The bar VALUES live in ampBars_/phaseBars_ - those
        // two are the edit, not a read-out of it (see applyBarsToFrame).
        int barDragPanel_ = -1;
        int barDragIndex_ = -1;
        float barDragValue_ = 0.0f;
        int barHoverPanel_ = -1;
        int barHover_ = -1;
        juce::Random random_;
        bool hoverClose_ = false;
        int hoverSeg_ = -1;
        int hoverRow_ = -1;
        int hoverCell_ = -1;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WavetableEditorPage)
    };
}
