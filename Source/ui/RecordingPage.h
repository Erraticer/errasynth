#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <memory>
// Named rather than reached for: this header drives the recorder the processor
// owns and calls loadSampleFile on it, so it needs the processor's definition
// and not whichever of the views below happened to pull it in.
#include "../PluginProcessor.h"
#include "../TakeRecorder.h"
#include "ErraSynthTheme.h"
#include "ModDrag.h"                // osui::moddrag::trace - the same trail the sample editor writes to
#include "NeuStyle.h"               // the neu toolbar channel and the lamp socket
#include "SampleEdit.h"             // bakeToFile / Pcm: the export path, reused rather than re-implemented
#include "UiSettings.h"             // the 3/5/10 limit, kept beside uiScale
#include "Visualisers.h"            // SampleView in take mode - the editor, not a second one

// ============================================================================
//  The REC page.
//
//  Records what the synth is playing and hands it to the same editor the SAMPLE
//  page has. The point of the page is that loop: play a patch, hit REC, hear
//  something worth keeping, stop, then drag the clip into the DAW or put it
//  straight into the sample slot as a new oscillator source.
//
//  Three decisions are what make it as small as it is:
//
//    - The audio comes from the engine's own output (OUT), tapped read-only in
//      processBlock. No input bus, no microphone, no change to what a host sees:
//      the VST3 and VST builds behave exactly as they did, and the standalone
//      getting a second use out of the recorder is a later stage rather than a
//      reason to widen this one.
//
//    - The editor is SampleView in take mode. Trim, fades, curves, level, the
//      zero-crossing snapping, the bake and the drag-to-file are the same code
//      the sample page runs - because two implementations of "what a fade means"
//      is how the picture and the file start disagreeing.
//
//    - A take is not a preset field, it is a file. TO SAMPLE bakes the edit and
//      writes it into Generated\ - the folder the synth already uses for material
//      it made on the user's behalf - then loads that file through the one door
//      every other sample uses. So what reaches the engine is a file the user can
//      find afterwards, and what a preset carries is a reference to it, exactly
//      as with any other sample.
//
//  The limit is 3/5/10 seconds, ten being the ceiling the recorder is sized for.
//  It is a preference rather than a preset field and lives in UiSettings for the
//  reason uiScale does: it says how the editor behaves, and importing someone
//  else's patch must not change it.
// ============================================================================
namespace osui
{
    // Where the recorder listens. One value in this stage, and the enum exists
    // anyway: the button, the tooltip and the recorder all have to agree on what
    // "the other one" would be, and a bool could not say it.
    enum class RecordSource { out, in };

    class RecordingPage : public juce::Component,
                          public ostheme::SkinAware
    {
    public:
        explicit RecordingPage (ErraSynthAudioProcessor& p)
            : proc_ (p), recorder_ (p.recorder())
        {
            for (auto* b : { &rec_, &srcOut_, &srcIn_, &lim3_, &lim5_, &lim10_, &toSample_, &saveAs_ })
            {
                dress (*b, false);
                addAndMakeVisible (*b);
            }

            // The record button carries the state in its own colour: grey while
            // there is nothing to do, red while the take is running. It is the
            // one control on this page a user hits without reading anything, so
            // it is also the one that gets a toggle state - and the toggle has
            // exactly one writer, applyRollingState(), so the button cannot
            // disagree with the recorder about whether it is rolling.
            ostheme::skinColour (rec_, juce::TextButton::buttonOnColourId, kDanger, 0.78f);
            refreshRecordInk();
            rec_.onClick = [this] { toggleRecording(); };
            rec_.setTooltip ("Record the synth's own output, up to " + juce::String (kMaxLimit) + " seconds");

            srcOut_.setTooltip ("Record OUT - what the synth is playing");
            srcOut_.onClick = [this] { setSource (RecordSource::out); };

            // IN is dimmed but still live. A disabled button swallows the click
            // and says nothing, which leaves a user pressing it to find out what
            // it does with no answer at all; this one dims, and pressing it puts
            // the reason on the row underneath. `setEnabled(false)` would also
            // make the state untestable, and "the button is there" is not the
            // same claim as "the button explains itself".
            ostheme::skinColour (srcIn_, juce::TextButton::textColourOffId, kOffText, 0.7f);
            srcIn_.setTooltip ("Input recording is unavailable");
            srcIn_.onClick = [this] { setSource (RecordSource::in); };

            lim3_.setTooltip ("Record for at most 3 seconds");
            lim5_.setTooltip ("Record for at most 5 seconds");
            lim10_.setTooltip ("Record for at most 10 seconds - the ceiling");
            lim3_.onClick  = [this] { setLimit (3); };
            lim5_.onClick  = [this] { setLimit (5); };
            lim10_.onClick = [this] { setLimit (10); };

            toSample_.onClick = [this] { sendToSample(); };
            toSample_.setTooltip ("Bake the edit and load the result into the sample oscillator");

            //  The third exit: the same bake, written where the user points
            //  instead of into Generated\ and instead of into the sample slot.
            //  It is a separate button rather than a modifier on the other two
            //  because "save this to my desktop" is a different intent, not a
            //  variation on "load this into the synth".
            saveAs_.onClick = [this] { if (takeReady()) view_->saveEditedSampleAs(); };
            saveAs_.setTooltip ("Save the take, with this edit applied, to a folder you pick");

            readout_.setFont (osui::valueFont (13.0f));
            ostheme::skinColour (readout_, juce::Label::textColourId, kHeadingText);
            readout_.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (readout_);

            info_.setFont (osui::valueFont (11.0f));
            ostheme::skinColour (info_, juce::Label::textColourId, kOffText);
            info_.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (info_);

            view_ = std::make_unique<SampleView> (proc_, true);
            view_->setTooltip ("Hold to hear the take. Drag the grips to trim, fade or adjust the level.");
            addChildComponent (*view_);

            //  The right button on the take opens the same menu the SAMPLE page
            //  has, and this page has a line to say what happened - so it takes
            //  the report instead of letting the view raise an alert.
            view_->onSavedAs = [this] (const juce::File& file, const juce::String& whyNot)
            {
                if (! file.existsAsFile())
                {
                    setInfo ("could not save the take: " + whyNot);
                    return;
                }

                setInfo ("saved  " + file.getFileName() + "   ->   "
                                   + file.getParentDirectory().getFullPathName());
            };

            setSource (RecordSource::out);
            setLimit (UiSettings::get().recLimitSeconds());
            context_ = proc_.recordingContext();
            auto draft = std::exchange (proc_.recordingDraft(), {});
            if (draft.context == context_)
            {
                takeNumber_ = draft.take;
                silentTake_ = draft.silent;
                peakDb_ = draft.peakDb;
                lastFile_ = draft.lastFile;
                if (draft.audio.ok())
                    view_->setTake (std::move (draft.audio.buffer), draft.audio.sampleRate,
                                    "Take " + juce::String (takeNumber_), draft.edit);
                // Only a take started by this REC session may claim a result
                // that finished while the host had the editor closed.
                rolling_ = draft.pending;
                if (rolling_)
                {
                    if (recorder_.isRecording())
                        publishLiveTake();
                    else
                    {
                        rolling_ = false;
                        finishTake();
                    }
                }
            }
            applyRollingState();
            if (! rolling_) updateInfo();
        }

        ~RecordingPage() override
        {
            if (context_ != proc_.recordingContext()) return;
            auto& draft = proc_.recordingDraft();
            draft.context = context_;
            draft.pending = rolling_;
            draft.take = takeNumber_;
            draft.peakDb = peakDb_;
            draft.silent = silentTake_;
            draft.lastFile = lastFile_;
            view_->detachTake (draft.audio, draft.edit);
        }

        void audioDropRefused()
        {
            setInfo ("REC records the synth output. Drop audio on SAMPLE to load it.");
        }

        // ---- the editor's timer ---------------------------------------------
        //  Everything about a recording that the page has to notice happens
        //  through this one call: the button, the readout, and - the part that
        //  matters - the *end* of a take, including the end the recorder chose
        //  itself when the limit ran out. Polling rather than a callback, because
        //  the audio thread is where that event is born and it is not a thread
        //  that may call into a component.
        void syncFromEngine()
        {
            if (const auto current = proc_.recordingContext(); current != context_)
            {
                context_ = current;
                rolling_ = silentTake_ = false;
                takeNumber_ = 0;
                lastFile_ = {};
                peakDb_ = -100.0f;
                view_->clearTake();
                applyRollingState();
                updateInfo();
            }
            const bool rolling = recorder_.isRecording();

            // The picture goes out before the view is asked to sync, because
            // while it is rolling the view reads the recorder's buffer and not
            // the engine's sample at all - and entering that mode here is what
            // stops the call below from replacing the live envelope with a read
            // of whatever the synth currently has loaded.
            if (rolling)
                publishLiveTake();

            // The take editor is a SampleView and nothing else pumps it. The
            // editor's timer ticks this page rather than the page's children, and
            // in take mode the view reads nothing from the engine at all - it
            // still has to be asked, because being asked is what publishes its
            // grips, and a grip nobody can locate is a grip no test can press.
            if (view_->isVisible())
                view_->syncFromEngine();

            if (rolling)
            {
                const double rate = juce::jmax (1.0, recorder_.sampleRate());
                readout_.setText (juce::String ((double) recorder_.written() / rate, 2)
                                      + " / " + juce::String ((double) limit_, 1) + " s",
                                  juce::dontSendNotification);
            }

            if (rolling != rolling_)
            {
                rolling_ = rolling;
                if (! rolling)
                    finishTake();
                applyRollingState();
            }

            // Only while it is moving. A 30 Hz repaint of a still page is the
            // kind of cost that shows up later as "the editor feels heavy".
            if (rolling_)
                repaint();
            else if (takeReady())
                refreshTarget();

            publishControls();
        }

        // ---- the picture while the take is still being made ------------------
        //  The view is handed the recorder's own pointers and the count that says
        //  how much of them is real. Nothing is copied - see liveWritten() in
        //  TakeRecorder.h for why reading under that count needs no lock, and
        //  why the alternative (a copy per tick) was not an option.
        //
        //  The axis is the recorder's own target and not the samples so far, so
        //  the ruler is drawn once and the waveform grows into it. That number is
        //  the limit in samples, which is also what the hairline under the bar
        //  counts to - "how much longer" and "how much wider" are the same fact
        //  and they cannot be allowed to disagree.
        void publishLiveTake()
        {
            const int axis = recorder_.target();
            if (axis <= 0)
                return;                    // not started yet; nothing to draw against

            view_->setLiveTake (recorder_.liveChannel (0), recorder_.liveChannel (1),
                                recorder_.channels(), recorder_.liveWritten(), axis,
                                recorder_.sampleRate(),
                                "Take " + juce::String (takeNumber_ + 1));
        }

        // ---- publishing the row ---------------------------------------------
        //  Same mechanism as the sample editor's grips and the preset bar's name
        //  zone: the rectangles go into the drag trace so a test can press where
        //  the app says the control is. Recomputing them in Python is how the two
        //  versions of the geometry drift apart, and a test that presses the
        //  wrong pixel reports "the button does nothing" about a button nobody
        //  pressed.
        //
        //  Each rectangle comes from the child's own getScreenBounds() rather
        //  than from the page's origin plus a local offset. With the editor's
        //  size steps in force the page sits under a transform, and only
        //  getScreenBounds() knows what that did to a 44px button.
        void publishControls (bool force = false)
        {
            if (! moddrag::traceEnabled() || ! isShowing())
                return;

            const auto now = juce::Time::getMillisecondCounter();
            if (! force && now - lastPublish_ < 250)
                return;
            lastPublish_ = now;

            auto line = [] (const char* what, const juce::Component& c)
            {
                const auto r = c.getScreenBounds();
                return juce::String ("recctl ") + what + " screen "
                     + juce::String (r.getX()) + " " + juce::String (r.getY()) + " "
                     + juce::String (r.getWidth()) + " " + juce::String (r.getHeight());
            };

            moddrag::trace (line ("rec",   rec_));
            moddrag::trace (line ("out",   srcOut_));
            moddrag::trace (line ("in",    srcIn_));
            moddrag::trace (line ("lim3",  lim3_));
            moddrag::trace (line ("lim5",  lim5_));
            moddrag::trace (line ("lim10", lim10_));
            moddrag::trace (line ("send",  toSample_));
            moddrag::trace (line ("save",  saveAs_));
            moddrag::trace (line ("info",  info_));

            // The page's own state, next to the rectangles that act on it. A
            // button that moved and a button that did nothing look identical
            // from the outside, and this is the line that says which happened.
            moddrag::trace ("recstate rolling=" + juce::String (rolling_ ? 1 : 0)
                            + " limit=" + juce::String (limit_)
                            + " take=" + juce::String (takeNumber_)
                            + " live=" + juce::String (takeReady() ? 1 : 0)
                            + " send=" + juce::String (toSample_.isEnabled() ? 1 : 0)
                            + " save=" + juce::String (saveAs_.isEnabled() ? 1 : 0));

            // What the picture is drawing against, on the same beat as the
            // rectangles. A waveform that is not moving and a waveform that is
            // drawing but has heard nothing look the same from a screenshot, and
            // `samples` climbing while `axis` stands still is the difference.
            moddrag::trace (rolling_
                            ? "reclive rolling samples=" + juce::String (recorder_.liveWritten())
                                  + " axis=" + juce::String (recorder_.target())
                                  + " rate=" + juce::String ((int) recorder_.sampleRate())
                                  + " ch=" + juce::String (recorder_.channels())
                            : "reclive idle samples=" + juce::String (recorder_.written())
                                  + " axis=0");
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            const auto bar = barArea();
            const auto outline = bar.toFloat();

            if (! view_->isVisible())
            {
                const auto area = view_->getBounds();
                g.setColour (kWidgetBg.withAlpha (0.5f));
                g.fillRoundedRectangle (area.toFloat(), 4.0f);
                g.setColour (kHeadingText);
                g.setFont (osui::valueFont (14.0f));
                g.drawFittedText ("Press REC, then play a few notes.", area.reduced (8),
                                  juce::Justification::centred, 2);
            }

            // A neu toolbar is a *channel*: the strip the controls stand in is
            // pressed into the page (inset) and each button stands back out of
            // it (raised, from the look and feel). The old drawing is the other
            // way round - a raised strip with the controls drawn flat on it -
            // which is exactly the pair of readings the style is built to tell
            // apart, so the branch cannot be folded into one path.
            if (neu::on())
                neu::inset (g, outline, 4.0f, kWidgetBg, 0.55f);
            else
            {
                g.setColour (kWidgetBg.withAlpha (0.75f));
                g.fillRoundedRectangle (outline, 4.0f);
            }

            // The take's own progress, drawn into the bar's bottom 3px. It is
            // the answer to "how much longer", which is the question a fixed
            // limit turns every recording into - and it costs the row nothing.
            if (rolling_)
            {
                juce::Graphics::ScopedSaveState saved (g);
                g.reduceClipRegion (bar.getX(), bar.getBottom() - 3, bar.getWidth(), 3);
                const auto line = juce::Rectangle<float> ((float) bar.getX(), (float) (bar.getBottom() - 3),
                                                          (float) bar.getWidth() * juce::jlimit (0.0f, 1.0f, recorder_.progress()),
                                                          3.0f);
                g.setColour (kDanger.withAlpha (0.85f));
                g.fillRect (line);
            }

            if (! neu::on())
            {
                g.setColour (kBody.withAlpha (0.55f));
                g.drawRoundedRectangle (outline.reduced (0.5f), 4.0f, 1.0f);
            }

            // The record lamp. Steady rather than blinking: a lamp blinking at
            // 30 Hz would be a strobe, and one blinking slowly would make a
            // screenshot test's result depend on when it was taken.
            //
            // The socket is what neu adds: without it a 9px disc on the bar is a
            // dot, and with it the dot reads as a lamp pushed through the panel -
            // the same "insetDisc, then the light" the pedal LEDs use, at the
            // scale this row has room for.
            if (neu::on())
            {
                neu::insetDisc (g, led_.expanded (1.8f), kWidgetBg, 0.45f);
                g.setColour (rolling_ ? kDanger : kOffText.withAlpha (0.40f));
                g.fillEllipse (led_);
            }
            else
            {
                g.setColour (rolling_ ? kDanger : kOffText.withAlpha (0.40f));
                g.fillEllipse (led_);
            }
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (osui::metrics::kPageEdgeX,
                                               osui::metrics::kPageEdgeY);
            // Bottom inset dropped to zero, as on the FX and MODULES pages: the
            // waveform is the last thing on the page and it grows, so the 6px
            // the page kept under it was a flat band of background between the
            // plot's card and the dock's. The dock starts on the page's bottom
            // edge and keeps 4px of padding of its own, so nothing touches.
            r.setBottom (getLocalBounds().getBottom());

            auto bar = r.removeFromTop (kBarH);
            r.removeFromTop (kGap);
            if (info_.getText().isNotEmpty())
            {
                info_.setBounds (r.removeFromTop (kInfoH));
                r.removeFromTop (kGap);
            }
            else
                info_.setBounds ({});
            view_->setBounds (r);

            auto b = bar.reduced (4, 4);

            rec_.setBounds (b.removeFromLeft (kRecW));
            b.removeFromLeft (osui::metrics::kGapRow);

            srcOut_.setBounds (b.removeFromLeft (kSrcW));
            b.removeFromLeft (osui::metrics::kGapChip);
            srcIn_.setBounds (b.removeFromLeft (kSrcW));
            b.removeFromLeft (osui::metrics::kGapBand);

            lim3_.setBounds (b.removeFromLeft (kLimW));
            b.removeFromLeft (osui::metrics::kGapChip);
            lim5_.setBounds (b.removeFromLeft (kLimW));
            b.removeFromLeft (osui::metrics::kGapChip);
            lim10_.setBounds (b.removeFromLeft (kLimW));
            b.removeFromLeft (osui::metrics::kGapBand);

            led_ = b.removeFromLeft (18).withSizeKeepingCentre (9, 9).toFloat();
            b.removeFromLeft (osui::metrics::kGapHair);

            // The right-hand exits are placed before the readout so the readout
            // absorbs whatever is left rather than a button being squeezed - a
            // button is the one thing on the row that must not come out shorter
            // than its own label.
            toSample_.setBounds (b.removeFromRight (kSendW));
            b.removeFromRight (osui::metrics::kGapChip);
            saveAs_.setBounds (b.removeFromRight (kSaveW));
            b.removeFromRight (osui::metrics::kGapGroup);
            readout_.setBounds (b);
        }

    private:
        // A page is 311 tall by metrics, and these four add up to less than that:
        // 40 + 6 + 22 + 6 = 74, leaving the editor 225 - which is above
        // SampleView's own 150px floor for switching its eight grips on, so the
        // take is editable rather than merely drawn.
        static constexpr int kBarH     = 40;
        static constexpr int kGap      = 6;
        static constexpr int kInfoH    = 22;
        static constexpr int kRecW     = 86;
        static constexpr int kSrcW     = 50;
        static constexpr int kLimW     = 44;
        static constexpr int kSendW    = 100;
        static constexpr int kSaveW    = 82;    // "SAVE AS" plus its padding

        static constexpr int kMaxLimit = 10;

        juce::Rectangle<int> barArea() const
        {
            return getLocalBounds()
                       .reduced (osui::metrics::kPageEdgeX, osui::metrics::kPageEdgeY)
                       .removeFromTop (kBarH);
        }

        void setSource (RecordSource s)
        {
            // Only OUT exists yet, and the button is drawn rather than hidden:
            // "can this record the input?" is a question the page should answer
            // with a greyed button and a tooltip, where a button simply absent
            // answers it with a puzzle.
            if (s == RecordSource::in)
            {
                setInfo ("Input recording is unavailable");
                inputNotice_ = true;
                if (moddrag::traceEnabled())
                    moddrag::trace ("recsrc in refused");
                return;
            }

            if (inputNotice_)
                updateInfo();
            source_ = s;
            dress (srcOut_, true);
            ostheme::skinColour (srcIn_, juce::TextButton::textColourOffId, kOffText, 0.7f);
        }

        void setLimit (int seconds)
        {
            limit_ = juce::jlimit (1, kMaxLimit, seconds);
            UiSettings::get().setRecLimitSeconds (limit_);
            updateLimitButtons();
        }

        void updateLimitButtons()
        {
            dress (lim3_,  limit_ == 3);
            dress (lim5_,  limit_ == 5);
            dress (lim10_, limit_ == 10);
        }

        // SkinAware. `dress` is a computed pair - the two fills are chosen by the
        // button's state, not by a slot - so the row cannot be put back from the
        // table. This re-runs the same paths the state setters use, and
        // deliberately not the constructor's blanket `dress (b, false)`: that is
        // a starting point, not the state the page is in.
        void refreshRecordInk()
        {
            const auto face = juce::Colour (kWidgetBg).overlaidWith (kDanger.withAlpha (0.78f));
            rec_.setColour (juce::TextButton::textColourOnId, ostheme::captionOn (face, juce::Colours::white));
        }

        void refreshSkinColours() override
        {
            refreshRecordInk();
            dress (srcOut_, true);
            dress (srcIn_, false);
            ostheme::skinColour (srcIn_, juce::TextButton::textColourOffId, kOffText, 0.7f);
            updateLimitButtons();
        }

        void toggleRecording()
        {
            if (context_ != proc_.recordingContext()) syncFromEngine();
            if (rolling_ || recorder_.isRecording())
            {
                recorder_.stop();
                // Finalise through the timer path before another click can
                // start a new recording and overwrite the pending take.
                syncFromEngine();
                return;
            }
            startTake();
        }

        void startTake()
        {
            if (! recorder_.start (limit_))
            {
                setInfo ("the engine is not prepared for recording yet");
                return;
            }

            // The edge is recorded here rather than left to the next poll. A
            // STOP that arrives before that poll would otherwise be a recording
            // that started and ended between two ticks, and the page would never
            // notice the take had existed.
            rolling_ = true;
            publishLiveTake();
            applyRollingState();

            if (moddrag::traceEnabled())
                moddrag::trace ("recstart src=" + juce::String (source_ == RecordSource::out ? "out" : "in")
                                + " limit=" + juce::String (limit_)
                                + " rate=" + juce::String ((int) recorder_.sampleRate())
                                + " ch=" + juce::String (recorder_.channels()));
        }

        // Called on the tick that a recording turns out to be over, whoever
        // ended it. stop() is what waits for the audio thread to leave the
        // buffer, so it is called even when the recorder stopped itself.
        void finishTake()
        {
            recorder_.stop();

            const int samples = recorder_.written();
            if (samples <= 0)
            {
                // Out of live mode first. The view has been drawing the recorder's
                // buffer for the whole of this take, and there is no take to hand
                // over - so it goes back to whatever it was showing before, which
                // for the usual case is the previous take. Leaving it live would
                // be a finished recording's picture still claiming to be running.
                view_->clearLiveTake();

                setInfo (view_->hasTake() ? "No audio frames recorded. Previous take kept."
                                         : "No audio frames recorded. Press REC and play again.");
                if (moddrag::traceEnabled())
                    moddrag::trace ("recdone take=" + juce::String (takeNumber_ + 1)
                                    + " samples=0 auto=" + juce::String (recorder_.autoStopped() ? 1 : 0));
                return;
            }

            ++takeNumber_;
            silentTake_ = recorder_.peak() == 0.0f;
            peakDb_ = juce::Decibels::gainToDecibels (recorder_.peak(), -100.0f);

            const juce::String name = "Take " + juce::String (takeNumber_);
            view_->setTake (recorder_.takeBuffer(), recorder_.sampleRate(), name);
            lastFile_ = {};

            if (moddrag::traceEnabled())
                moddrag::trace ("recdone take=" + juce::String (takeNumber_)
                                + " samples=" + juce::String (samples)
                                + " rate=" + juce::String ((int) recorder_.sampleRate())
                                + " peak_db=" + juce::String (peakDb_, 2)
                                + " auto=" + juce::String (recorder_.autoStopped() ? 1 : 0));

            updateInfo();
        }

        // Selection changes do not bump the bank version. Capture both so
        // a confirmation can never move to a different row or a new preset.
        struct Target
        {
            const vital::Sample* sample = nullptr;
            int version = -1, index = -1, count = 0;

            bool operator== (const Target& other) const
            {
                return sample == other.sample && version == other.version
                    && index == other.index && count == other.count;
            }
        };

        Target currentTarget() const
        {
            const auto* s = proc_.engine().getSample();
            if (s == nullptr || s->selectedZone() < 0 || s->selectedZone() >= s->zoneCount())
                return {};
            return { s, s->getBankVersion(), s->selectedZone(), s->zoneCount() };
        }

        static juce::String targetLabel (const Target& target)
        {
            if (target.sample == nullptr) return "Select a zone in SAMPLE";
            const auto& z = target.sample->zone (target.index);
            juce::String label;
            label << "Zone " << (target.index + 1) << "/" << target.count << "   MIDI " << z.low_key;
            if (z.high_key != z.low_key) label << "-" << z.high_key;
            if (z.low_key != z.high_key || z.root != z.low_key) label << "   Root " << z.root;
            return label;
        }

        static juce::String targetName (const Target& target)
        {
            // Match ControlServer_Sample for legacy single-file presets.
            // In a kit the zone table owns each name, including White Noise.
            const auto& name = target.sample->zone (target.index).name;
            if (target.count == 1 && (name.empty() || name == "White Noise"))
            {
                const auto bankName = target.sample->getName();
                if (! bankName.empty()) return juce::String (bankName);
            }
            return name.empty() ? juce::String ("Unnamed zone") : juce::String (name);
        }

        void refreshTarget (bool force = false)
        {
            const auto target = currentTarget();
            if (! force && target == displayedTarget_) return;
            displayedTarget_ = target;
            const auto label = targetLabel (target);
            readout_.setText (label, juce::dontSendNotification);
            toSample_.setTooltip ("Send this take to SAMPLE. " + label);
            toSample_.setEnabled (target.sample != nullptr && ! confirming_);
        }

        void targetChanged()
        {
            if (! takeReady()) return;
            refreshTarget (true);
            setInfo ("The take or SAMPLE target changed. Check the target and press TO SAMPLE again.");
        }

        void sendToSample()
        {
            if (confirming_ || ! takeReady())
                return;

            const auto target = currentTarget();
            if (target.sample == nullptr || ! (target == displayedTarget_))
                return targetChanged();

            if (target.sample->zoneSampleLength (target.index) <= 0)
                return writeTake (target);

            const juce::Component::SafePointer<RecordingPage> safe (this);
            const auto take = takeNumber_;
            const auto edit = view_->edit();
            const auto name = targetName (target);
            confirming_ = true;
            toSample_.setEnabled (false);
            juce::AlertWindow::showAsync (
                juce::MessageBoxOptions()
                    .withIconType (juce::MessageBoxIconType::QuestionIcon)
                    .withTitle ("Replace audio in SAMPLE?")
                    .withMessage (targetLabel (target) + "\n" + name
                                  + (silentTake_ ? "\n\nThis take is silent." : "")
                                  + "\n\nReplace this zone's audio and edits with "
                                  + view_->takeName() + "? Its key range and root will stay the same."
                                  + (target.count > 1 ? "\nThe kit keeps its level, routing and on/off state." : ""))
                    .withButton ("Replace")
                    .withButton ("Cancel")
                    .withAssociatedComponent (this),
                [safe, target, take, edit, name] (int chosen)
                {
                    if (safe == nullptr) return;
                    safe->confirming_ = false;
                    if (! safe->takeReady()) return;
                    safe->refreshTarget (true);
                    if (chosen != 1) return;
                    const auto& now = safe->view_->edit();
                    if (! (target == safe->currentTarget()) || targetName (target) != name
                        || take != safe->takeNumber_ || now.in != edit.in || now.out != edit.out
                        || now.fadeIn != edit.fadeIn || now.fadeOut != edit.fadeOut
                        || now.curveIn != edit.curveIn || now.curveOut != edit.curveOut
                        || now.levelDb != edit.levelDb)
                        return safe->targetChanged();
                    safe->writeTake (target);
                });
        }

        void writeTake (const Target& target)
        {
            // Validate on the message thread before creating any generated file.
            if (! takeReady() || target.sample == nullptr || ! (target == currentTarget()))
                return targetChanged();

            sampleedit::Pcm pcm;
            pcm.buffer.makeCopyOf (view_->takeAudio());
            pcm.sampleRate = view_->takeRate();

            // Take numbers restart in each editor. Keep every send distinct,
            // including simultaneous sends from different plugin instances.
            const auto stem = juce::File::createLegalFileName (view_->takeName()) + "_"
                            + juce::Uuid().toString();
            const auto out = ErraSynthAudioProcessor::generatedAudioDir()
                                 .getNonexistentChildFile (stem, "_edit.wav", false);
            juce::String whyNot;
            if (! sampleedit::writeBakedFile (pcm, view_->edit(), out, whyNot, sampleedit::WavTarget::createNew))
            {
                setInfo ("could not write the take: " + whyNot);
                if (moddrag::traceEnabled())
                    moddrag::trace ("recload ok=0 why=" + whyNot);
                return;
            }

            const juce::String error = proc_.loadSampleFile (out, view_->takeName(), target.index);
            if (error.isNotEmpty())
            {
                setInfo ("written, but the sample slot refused it: " + error);
                if (moddrag::traceEnabled())
                    moddrag::trace ("recload ok=0 why=" + error + " file=" + out.getFullPathName());
                return;
            }

            // Keep the full generated path visible without renaming the zone
            // after the unique file suffix.
            lastFile_ = out.getFullPathName();
            refreshTarget (true);
            if (moddrag::traceEnabled())
                moddrag::trace ("recload ok=1 file=" + lastFile_);
            updateInfo();
        }

        bool takeReady() const
        {
            return context_ == proc_.recordingContext()
                && ! rolling_ && ! recorder_.isRecording() && view_->hasTake();
        }

        void applyRollingState()
        {
            rec_.setToggleState (rolling_, juce::dontSendNotification);
            rec_.setButtonText (rolling_ ? "STOP" : "REC");

            // The limit is a property of the take being made, so it cannot move
            // in the middle of one: a limit that shifted under a running take is
            // a take whose length the page cannot state.
            for (auto* b : { &lim3_, &lim5_, &lim10_ })
                b->setEnabled (! rolling_);

            const bool ready = takeReady();
            toSample_.setEnabled (false);
            saveAs_.setEnabled (ready);
            view_->setVisible (rolling_ || ready);
            readout_.setJustificationType (rolling_ ? juce::Justification::centredLeft
                                                    : juce::Justification::centredRight);

            if (rolling_)
                setInfo ("Recording output   /   " + juce::String (limit_) + " s max");
            else if (ready)
                refreshTarget (true);
            else
                readout_.setText ({}, juce::dontSendNotification);

            repaint();
        }

        void setInfo (const juce::String& text)
        {
            inputNotice_ = false;
            const bool layoutChanged = info_.getText().isEmpty() != text.isEmpty();
            info_.setText (text, juce::dontSendNotification);
            if (layoutChanged && getWidth() > 0)
                resized();
        }

        void updateInfo()
        {
            if (! takeReady())
            {
                setInfo ({});
                return;
            }

            const double rate = juce::jmax (1.0, view_->takeRate());
            const int samples = view_->takeAudio().getNumSamples();
            const auto& e = view_->edit();

            juce::String text;
            text << "TAKE " << takeNumber_
                 << (silentTake_ ? "   SILENT" : "")
                 << "   " << juce::String ((double) samples / rate, 2) << " s"
                 << "   " << juce::String ((int) rate) << " Hz"
                 << "   " << juce::String (view_->takeAudio().getNumChannels()) << " ch"
                 << "   peak " << juce::String (peakDb_, 1) << " dBFS"
                 << "   kept " << juce::String (e.kept() * 100.0f, 0) << "%";
            if (std::abs (e.levelDb) > 0.05f)
                text << "   level " << juce::String (e.levelDb, 1) << " dB";
            if (lastFile_.isNotEmpty())
                text << "   -> " << lastFile_;

            setInfo (text);
        }

        // The one shape every button on the row is drawn with. A member rather
        // than a lambda local to the constructor because the limit buttons and
        // OUT are re-dressed whenever the state they show changes.
        //
        // `on` is a colour and not a toggle state on purpose. All but one of
        // these buttons are not toggles - pressing 10s twice is not "off" - and
        // making them toggles would leave the *hover* colour as the only thing
        // telling a user which limit is in force.
        static void dress (juce::TextButton& b, bool on)
        {
            b.setClickingTogglesState (false);
            b.setWantsKeyboardFocus (false);
            //  Through skinColour, not setColour. `dress` runs from the
            //  constructor and again whenever the state it shows changes, and a
            //  raw setColour leaves no record of which slot the value came from -
            //  so a live skin change walked straight past these and the row kept
            //  the skin it was dressed under. Measured on NeuLight -> stock:
            //  REC and TO SAMPLE stayed #e8ecf4@90% over a dark page, which is
            //  the old skin's kWidgetBg and the only two buttons on the row that
            //  `dress` touches from their own state callbacks.
            ostheme::skinColour (b, juce::TextButton::buttonColourId,
                                 on ? kHeadingBg : kWidgetBg, on ? -1.0f : 0.9f);
            ostheme::skinColour (b, juce::TextButton::textColourOffId,
                                 on ? kHeadingText : kOffText);
        }

        ErraSynthAudioProcessor& proc_;
        errasynth::TakeRecorder& recorder_;

        juce::TextButton rec_ { "REC" };
        juce::TextButton srcOut_ { "OUT" };
        juce::TextButton srcIn_ { "IN" };
        juce::TextButton lim3_ { "3s" };
        juce::TextButton lim5_ { "5s" };
        juce::TextButton lim10_ { "10s" };
        juce::TextButton toSample_ { "TO SAMPLE" };
        juce::TextButton saveAs_ { "SAVE AS" };
        juce::Label readout_;
        juce::Label info_;
        std::unique_ptr<SampleView> view_;

        RecordSource source_ = RecordSource::out;
        int limit_ = 5;
        std::uint64_t context_ = 0;
        bool rolling_ = false;
        bool inputNotice_ = false;
        Target displayedTarget_;
        bool confirming_ = false;
        bool silentTake_ = false;
        int takeNumber_ = 0;
        float peakDb_ = -100.0f;
        juce::String lastFile_;
        juce::Rectangle<float> led_;
        juce::uint32 lastPublish_ = 0;   // the throttled publishControls()

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RecordingPage)
    };
}
