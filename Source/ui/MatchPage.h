#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <memory>
#include <vector>

#include "ControlWidgets.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "PluginProcessor.h"
#include "../SampleAnalyzer.h"     // ossample::analyzeFile: the same analyser `sample info` runs
#include "../WavetableImport.h"    // oswt::applyAudioFile: BUILD cuts the table with it
#include "json/json.h"             // the nlohmann json vendored with vital

// ============================================================================
//  MATCH — the tab where a piece of recorded audio becomes a patch.
//
//  Why this is a page and not a button somewhere
//  ---------------------------------------------
//  Turning a wav into a preset is not one action, it is a claim about a sound,
//  and a claim needs evidence next to it. The thing the user has to be able to
//  judge is "did the synth end up with the same sound", and that judgement is
//  visual before it is audible: the waveform they handed over, the table that
//  was cut from it, and where the spectrum of the built patch sits against the
//  spectrum of the source. A button that closes a dialog and leaves a new file
//  in a list shows none of that, so this page answers three questions in three
//  panels:
//
//      SOURCE   what did I give it          — the waveform, and its numbers
//      TABLE    what did it make of it      — the frames, cut from the periods
//      BANDS    how close did it get        — 8 log bands, target vs rendered
//
//  The page owns no measurement of its own, and that is deliberate. f0, the
//  periodicity verdict and the band energies come from `ossample::analyzeFile`,
//  which is the same analyser the control port's `sample info` runs - one
//  implementation, so the page and the CLI can never disagree about a file.
//  The rendered bands come from `analyseLoadedPreset`, which is what the
//  `analyze` command reports, for the same reason. The page's job is to run
//  those two and put the answers side by side.
//
//  What it does compute is only what is cheap, local and impossible to get
//  wrong: duration, peak, RMS, crest, straight off the samples it already
//  decoded to draw the waveform.
//
//  Why the analysis runs on another thread
//  ---------------------------------------
//  analyzeFile() is O(n log n) over up to 2^24 samples. That is ~50 ms on a
//  one-second hit and seconds on a long take, and this page lives in a plugin
//  whose editor must not hold the host's message thread while it thinks. So
//  the file is handed to the shared ThreadPool and the answer comes back on
//  the message thread, tagged with a generation counter so a second drop
//  discards the first one's late arrival instead of overwriting it.
//
//  The one interaction that decides the feature
//  --------------------------------------------
//  Drop a wav anywhere on the page: it is measured while you watch, and F0 is
//  editable, because auto-detection is a good guess and not an authority
//  (Serum's lesson: every number you cannot correct is a number that is
//  wrong for somebody). BUILD then cuts the table, loads it into oscillator 1
//  from a fresh Init patch and measures what came out.
// ============================================================================
namespace osui
{
    class MatchPage : public juce::Component,
                      public ostheme::SkinAware,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
    {
    public:
        explicit MatchPage (ErraSynthAudioProcessor& p)
            : proc_ (p)
        {
            formats_.registerBasicFormats();

            build_.setEnabled (false);
            save_ .setEnabled (false);
            build_.setTooltip ("Waiting for an analysis.");
            save_ .setTooltip ("Writes the preset, its wav and a match report.");

            drop_.onClick = [this] { chooseFile(); };
            build_.onClick = [this] { buildPreset (false); };
            save_ .onClick = [this] { savePreset(); };

            //  F0, editable. A double click opens the number; Enter commits and
            //  Escape backs out, which is what Label gives for free and what
            //  every editable readout in the plugin already does.
            f0Label_.setJustificationType (juce::Justification::centredRight);
            f0Label_.setEditable (false, true, false);
            f0Label_.setFont (valueFont (metrics::kFontTitle));
            f0Label_.setColour (juce::Label::textColourId, kBodyText.withAlpha (0.92f));
            f0Label_.setColour (juce::Label::textWhenEditingColourId, kBodyText);
            f0Label_.setColour (juce::Label::backgroundWhenEditingColourId, kPlotBg);
            f0Label_.setVisible (false);
            f0Label_.onTextChange = [this] { commitF0Edit(); };
            addAndMakeVisible (f0Label_);

            for (auto* b : { &drop_, &build_, &save_ })
                addAndMakeVisible (*b);

            //  ERRA_SYNTH_MATCH_WAV=<path> opens with that file already measured.
            //
            //  Same footing as ERRA_SYNTH_TAB and ERRA_SYNTH_SKIN_EDIT: a page
            //  whose whole content arrives through one gesture is a page that
            //  cannot be photographed, and "I could not check it" is not an
            //  answer for the panel that decides whether the feature works.
            //  One env var, no UI, no state that survives a normal launch.
            if (const char* preload = std::getenv ("ERRA_SYNTH_MATCH_WAV"))
            {
                const juce::File f (juce::String::fromUTF8 (preload));
                if (f.existsAsFile())
                    loadFile (f);
            }

            //  ERRA_SYNTH_MATCH_BUILD=1 presses BUILD PRESET as soon as the
            //  measurement lands.
            //
            //  Why a second variable rather than trusting a click: the page's
            //  buttons are ordinary TextButtons, but this page is where the
            //  feature gets verified, and a verification that depends on a
            //  synthetic mouse hit-test can fail for reasons that are not bugs -
            //  window activation, DPI mapping, a host that eats input. This calls
            //  the same buildPreset() the button's onClick calls, so what it
            //  proves is everything except the pixel the pointer landed on.
            //  Same one-variable, no-state-that-survives-launch footing as above.
            if (std::getenv ("ERRA_SYNTH_MATCH_BUILD") != nullptr)
                autoBuild_ = true;
        }

        // ---- the editor's timer ---------------------------------------------
        //  Reads the loaded patch's name for the foot line and nothing else.
        //  Cheap on purpose: everything else on this page changes when the user
        //  acts, not when the engine does.
        void syncFromEngine()
        {
            auto now = proc_.engine().getPresetName();
            if (now == patchName_)
                return;

            patchName_ = now;
            repaint (footR_);
        }

        // ---- the seam the CLI drives ----------------------------------------
        //  Called from the control port once `match` exists. Kept as plain
        //  setters rather than a struct so a half-filled page is impossible:
        //  each one owns exactly the panel it feeds.
        void setSource (const juce::String& path)
        {
            loadFile (juce::File (path));
        }

        void setAnalysis (double f0Hz, double periodicity, double attackMs,
                          double centroidHz, int frames,
                          const std::array<float, 8>& targetDb)
        {
            f0_          = f0Hz;
            periodicity_ = periodicity;
            attackMs_    = attackMs;
            centroidHz_  = centroidHz;
            frames_      = frames;
            bandTarget_  = targetDb;

            analysed_ = true;
            build_.setEnabled (true);
            build_.setTooltip ("Cut the table, load it and save a preset.");
            refreshBuildButtonText();
            refreshF0Label();
            repaint();
        }

        void setRenderedBands (const std::array<float, 8>& renderedDb)
        {
            bandRendered_ = renderedDb;
            rendered_ = true;
            save_.setEnabled (true);
            repaint (bandsR_);

            //  ERRA_SYNTH_MATCH_SAVE=<path>: press SAVE itself, for the same
            //  reason ERRA_SYNTH_MATCH_BUILD presses BUILD - the chooser is a
            //  modal-native window and no synthetic click reaches it. Same
            //  one-variable footing: it calls writeBundle(), which is what the
            //  button's callback calls.
            if (const char* saveTo = std::getenv ("ERRA_SYNTH_MATCH_SAVE");
                saveTo != nullptr && *saveTo != 0 && ! autoSaved_)
            {
                autoSaved_ = true;

                juce::Component::SafePointer<MatchPage> safe (this);
                const juce::File target (juce::String::fromUTF8 (saveTo));

                juce::MessageManager::callAsync ([safe, target]
                {
                    if (auto* page = safe.getComponent())
                    {
                        target.getParentDirectory().createDirectory();
                        page->writeBundle (target);
                    }
                });
            }
        }

        void setBranch (const juce::String& text, bool wavetable)
        {
            branch_        = text;
            branchIsTable_ = wavetable;
            refreshBuildButtonText();
            repaint (readoutR_);
        }

        //  One button, two destinations, and the label is the only place the
        //  difference is said. L1 has a period and gets cut into a wavetable;
        //  L0 has none and gets played as a sample. Before this, both said
        //  "BUILD PRESET" and the L0 press answered with a sentence in the
        //  status line - a button whose label lies about what it does.
        void refreshBuildButtonText()
        {
            //  "Waiting for an analysis" is its own state: the label says BUILD
            //  PRESET before there is anything to build, because a button that
            //  announces a branch the page has not decided yet is a guess.
            build_.setButtonText (armed_ ? "CONFIRM REPLACE"
                                        : (! analysed_ ? "BUILD PRESET"
                                                       : (branchIsTable_ ? "BUILD PRESET"
                                                                         : "LOAD AS SAMPLE")));
        }

        // ---- what the control port reads back -------------------------------
        //  One snapshot rather than a getter per field, because the fields are
        //  only meaningful together: a button saying LOAD AS SAMPLE with no
        //  source is a different state from the same label with one, and
        //  "armed" means nothing without the label it changed.
        //
        //  This is the read half of the seam setSource/setAnalysis were written
        //  for. Without it a verification can only be done by clicking, and a
        //  synthetic click that misses is indistinguishable from a feature that
        //  does not work.
        nlohmann::json describe() const
        {
            nlohmann::json b = nlohmann::json::object();

            b["source"]      = filePath_.toStdString();
            b["analysed"]    = analysed_;
            b["branch"]      = branch_.toStdString();
            b["wavetable"]   = branchIsTable_;
            b["f0"]          = f0_;
            b["periodicity"] = periodicity_;
            b["frames"]      = frames_;
            b["rendered"]    = rendered_;
            b["armed"]       = armed_;
            b["button"]      = build_.getButtonText().toStdString();
            b["status"]      = status_.toStdString();
            b["builtFrom"]   = builtFrom_.toStdString();
            b["patch"]       = patchName_.toStdString();
            b["worstBandDb"] = worstBandDb_;
            return b;
        }

        // ---- the three things the buttons do --------------------------------
        //  All three are message-thread entry points.
        //
        //  Reading the file is the only one that can take unbounded time - the
        //  analysis is O(n log n) over up to 2^24 samples, so a ten-minute take
        //  is seconds - so that one runs on the shared pool. It is also the only
        //  one that can be made safe there: the job needs nothing but the path,
        //  and the answer comes back through SafePointer, so a page that is
        //  closed mid-measurement simply drops it.
        //
        //  The render in BUILD stays on the message thread on purpose. It needs
        //  the processor, which outlives the editor but not the plugin, and a
        //  pooled job holding a reference to it is a use-after-free waiting for
        //  someone to close the window at the wrong moment. Two seconds of
        //  frozen UI after a deliberate click is the cheaper price.
        void requestAnalysis (const juce::File& file)
        {
            const juce::String path = file.getFullPathName();
            juce::Component::SafePointer<MatchPage> safe (this);

            status_ = "measuring " + file.getFileName() + " ...";
            repaint (footR_);

            analysisPool_.addJob (new MatchJob ("match-analyze", [safe, path]
            {
                const auto a = ossample::analyzeFile (juce::File (path));
                juce::MessageManager::callAsync ([safe, a]
                {
                    if (auto* page = safe.getComponent())
                        page->applyAnalysis (a);
                });
            }), true);
        }

        void applyAnalysis (const ossample::Analysis& a)
        {
            //  A second drop while the first was still measuring: the answer is
            //  about a file nobody is looking at any more. Matched on the path
            //  rather than a counter, because the path is the identity the page
            //  actually displays.
            if (a.file.isNotEmpty() && a.file != filePath_)
                return;

            if (a.f0Hz <= 0.0)
            {
                analysed_   = false;
                branch_     = "NO PITCH";
                branchIsTable_ = false;
                refreshBuildButtonText();
                status_     = a.notes.isNotEmpty() ? a.notes
                                                   : juce::String ("no period found");
                build_.setEnabled (false);
                build_.setTooltip ("There is nothing periodic to cut a table from.");
                refreshF0Label();
                repaint();
                return;
            }

            f0_          = a.f0Hz;
            periodicity_ = a.periodicity;
            attackMs_    = a.attackMs;
            centroidHz_  = a.centroidHz;
            bandTarget_  = a.targetDb;
            f0Edited_    = false;
            predictedFrames_ = a.frames;

            //  What BUILD cuts at. The tracker's own periods are per-frame, and a
            //  FileSource holds one window for the whole table, so the cut uses
            //  their median - the same number `frames` was predicted from.
            periodSamples_ = medianPeriod (a.periods);
            analysedRate_  = a.sampleRate;

            branch_        = ossample::branchName (a.branch);
            branchIsTable_ = a.branch != ossample::Branch::kSampler;

            setAnalysis (f0_, periodicity_, attackMs_, centroidHz_, 0, bandTarget_);
            setBranch (branch_, branchIsTable_);

            if (! branchIsTable_)
            {
                build_.setTooltip ("No usable period, so there is no table to cut. "
                                   "This loads the recording into the sampler instead, "
                                   "from a fresh Init patch.");
                status_ = a.notes.isNotEmpty() ? a.notes
                                               : juce::String ("no usable period - "
                                                                "sample branch");
            }
            else
            {
                build_.setTooltip ("Cut " + juce::String (predictedFrames_)
                                     + " frames, load them into oscillator 1 "
                                       "from a fresh Init patch, and measure the result.");
                status_ = juce::String (juce::roundToInt (f0_) ) + " Hz  ·  note "
                        + juce::String (midiNote()) + "  ·  "
                        + juce::String (predictedFrames_) + " frames to cut";
            }

            repaint();

            if (autoBuild_)
            {
                autoBuild_ = false;

                //  One turn later, so the readout is on screen before the render
                //  freezes it: a page that goes still with empty panels reads as
                //  a hang.
                juce::Component::SafePointer<MatchPage> safe (this);
                juce::MessageManager::callAsync ([safe]
                {
                    if (auto* page = safe.getComponent())
                        page->buildPreset (true);
                });
            }
        }

        //  F0, by hand. Auto-detection is a good guess, not an authority: on a
        //  sampled instrument with a strong octave partial it reads the octave,
        //  and the note the built patch is measured at is then an octave wrong
        //  with it - which moves every band, because the band edges are fixed in
        //  Hz and the table is not.
        //
        //  What it does *not* do yet is change how the table is cut: the
        //  conversion is vital's own initFromSplicedAudioFile(), which runs its
        //  own detector (file_source.cpp, detectWaveEditTable). Correcting that
        //  means writing the period-synchronous cut here instead of calling it,
        //  which is S3 work. Until then the tooltip says so rather than letting
        //  the number imply more than it does.
        void commitF0Edit()
        {
            if (! analysed_)
                return;

            const double entered = f0Label_.getText().getDoubleValue();

            if (entered < ossample::kF0Min || entered > 4000.0)
            {
                refreshF0Label();
                return;
            }

            if (std::abs (entered - f0_) < 1.0e-9)
                return;

            f0_       = entered;
            f0Edited_ = true;
            frames_   = 0;
            rendered_ = false;
            save_ .setEnabled (false);

            status_ = "f0 set by hand: " + juce::String (f0_, 2) + " Hz  ·  note "
                    + juce::String (midiNote()) + "  ·  rebuild to re-measure";
            refreshF0Label();
            repaint();
        }

        //  `force` skips the "this will replace the loaded patch" press:/n        //  it is for the verification hook, which has already decided.
        void buildPreset (bool force)
        {
            if (! analysed_ || filePath_.isEmpty())
                return;

            const juce::File file (filePath_);

            if (! file.existsAsFile())
            {
                status_ = "the source file is gone: " + file.getFileName();
                repaint (footR_);
                return;
            }

            //  A patch is rebuilt from Init, not layered onto whatever is loaded,
            //  because the band comparison measures the whole chain: a filter or
            //  an effect left over from the previous preset would be measured as
            //  if it were part of this table.
            //
            //  That makes BUILD destructive, so it asks - once, and only when
            //  there is something to lose. A dialog here would be a modal window
            //  inside a plugin editor, which is the one thing that does not
            //  reliably work in every host; two presses of the same button is
            //  the same question with no window in it.
            if (hasSomethingToLose() && ! armed_ && ! force)
            {
                armed_ = true;
                refreshBuildButtonText();
                startTimer (4000);
                status_ = "BUILD starts from Init and discards \"" + patchName_
                        + "\" - press CONFIRM REPLACE to go ahead";
                repaint (footR_);
                return;
            }

            armed_ = false;
            stopTimer();
            refreshBuildButtonText();


            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));

            if (reader == nullptr || reader->lengthInSamples <= 0)
            {
                status_ = "cannot read " + file.getFileName();
                repaint (footR_);
                return;
            }

            //  Reset only once the file is known to be readable, so a bad file
            //  cannot cost the user the patch they had. initEngine() calls
            //  init() on the creators but does not replace them, which is why
            //  the pointer below is taken after it rather than before - and why
            //  taking it at all is safe.
            proc_.engine().loadInitPreset();

            if (! branchIsTable_)
            {
                loadAsSample();
                return;
            }

            auto* creator = proc_.engine().getWavetableCreator (0);

            if (creator == nullptr)
            {
                status_ = "no wavetable slot 0";
                repaint (footR_);
                return;
            }

            //  kWavetableSplice, cut at the period the analysis measured. The
            //  style alone does NOT give a period-synchronous cut - vital's
            //  splice path leaves FileSource's window at 2048 samples and never
            //  calls detectPitch (see the banner in WavetableImport.h), so the
            //  period has to be passed in or a 220 Hz pluck comes out about 10x
            //  too high. An edited F0 wins over the measured period: the user
            //  changing the number is the user saying which pitch to cut at.
            const double periodSamples = f0Edited_ && f0_ > 0.0 && analysedRate_ > 0.0
                                       ? analysedRate_ / f0_
                                       : periodSamples_;

            const int loaded = oswt::applyAudioFile (*creator, *reader,
                                                    WavetableCreator::kWavetableSplice,
                                                    file.getFileNameWithoutExtension(),
                                                    periodSamples);

            if (loaded <= 0)
            {
                status_ = "the table came out empty";
                repaint (footR_);
                return;
            }

            if (auto* table = proc_.engine().getWavetable (0))
            {
                frames_ = table->numFrames();
                dumpTable (*table);
            }

            //  What the engine holds from here on is this page's own output, and
            //  the preset name was reset to empty by loadInitPreset - so the pair
            //  (source path, name at build time) is what "nothing to lose" means.
            //  Read into patchName_ as well, because the editor's tick may not
            //  have run since the reset and a second press inside that window
            //  would otherwise compare against the discarded name.
            builtFrom_      = filePath_;
            builtPatchName_ = proc_.engine().getPresetName();
            patchName_      = builtPatchName_;

            rendered_ = false;
            save_.setEnabled (false);
            status_ = "built " + juce::String (frames_) + " frames at "
                    + juce::String (periodSamples, 1) + " smp/frame - measuring ...";
            repaint();

            measureRenderedBands();
        }

        //  L0's exit: the recording has no usable period, so no table exists to
        //  cut - but the sampler plays a recording as it is, which is the honest
        //  answer for a drum hit, a breath or a spoken word. It runs after
        //  loadInitPreset for the same reason the table path does: the band
        //  comparison must measure this recording and nothing left over from a
        //  previous patch.
        void loadAsSample()
        {
            const juce::File file (filePath_);
            const juce::String name = file.getFileNameWithoutExtension();

            //  loadSampleFile already opens the sampler, gives it the engine's
            //  own default level and names the routing - the three things that
            //  stand between a decoded file and the speakers. What it does not
            //  do is turn anything else off, and it should not: a load may add
            //  its own source, it may not reach over and switch off a module.
            const juce::String error = proc_.loadSampleFile (file, name);

            if (error.isNotEmpty())
            {
                status_ = "could not load it as a sample: " + error;
                repaint (footR_);
                return;
            }

            //  Here the page owns the whole patch, so it does switch the
            //  oscillator off. A sine from Init plus the recording would be two
            //  sounds, and the bands below would describe neither of them.
            proc_.setControlValue ("osc_1_on", 0.0f);

            frames_         = 0;
            builtFrom_      = filePath_;
            builtPatchName_ = proc_.engine().getPresetName();
            patchName_      = builtPatchName_;

            rendered_ = false;
            save_.setEnabled (false);
            status_ = "loaded as a sample - no usable period, so this plays the "
                      "recording itself, not a synth patch";
            repaint();

            measureRenderedBands();
        }

        //  Whether a build would discard something the user cannot get back.
        //
        //  The old test was "the loaded patch has a name that is not Init" - a
        //  test about a name, not about ownership. It cannot tell this page's own
        //  output (which has no name at all, because every build starts from
        //  Init) from an unnamed state the host restored. The test is now about
        //  ownership, which is what actually decides whether pressing again
        //  costs anything.
        //
        //  Rebuilding over this page's own output costs nothing - it exists only
        //  here, and a build is how it is made - so it does not ask, which is
        //  what makes the button usable twice. Anything else in the engine is
        //  somebody's work: a preset the user loaded, a project the host
        //  restored, or this page's own output after the user replaced it.
        bool hasSomethingToLose() const
        {
            if (patchName_.isEmpty() && builtFrom_.isEmpty())
                return false;               // a fresh Init patch: nothing to lose

            //  Deliberately not "the same source file": a build is how a patch
            //  is made here, and trying a second recording is the same gesture
            //  as trying the first. What matters is whether the name the build
            //  left behind is still the name in the engine - if it is, nothing
            //  but this page's own output is loaded, and rebuilding costs
            //  nothing but the render.
            const bool engineHoldsThisPagesWork = builtFrom_.isNotEmpty()
                                               && patchName_ == builtPatchName_;
            return ! engineHoldsThisPagesWork;
        }

        //  ERRA_SYNTH_MATCH_DUMP=<wav path>: write the frames the engine will
        //  actually read, all of them, one after another.
        //
        //  This exists because "the table is wrong" and "the playback is wrong"
        //  produce the same band numbers and are not the same bug. The saved
        //  .vital only records the *source* - window size, keyframe starts - so
        //  it can say what was asked for and never what came out. The runtime
        //  buffer is the only place the two can be compared, and measuring the
        //  render alone cannot separate them.
        //
        //  Env-guarded like the auto-BUILD hook: a debugging channel, not a
        //  control, and nothing in the product reads the file back.
        void dumpTable (vital::Wavetable& table)
        {
            const char* path = std::getenv ("ERRA_SYNTH_MATCH_DUMP");
            if (path == nullptr || *path == 0)
                return;

            const int frames = table.numFrames();
            const int size   = vital::WaveFrame::kWaveformSize;

            //  Two channels: the frame the oscillator would read, and the
            //  harmonic amplitudes the oscillator *does* read.  The oscillator
            //  resynthesises from the amplitude table, not from these samples,
            //  so the two disagreeing is a bug the sound cannot describe -
            //  both channels look like "a wavetable" from outside.
            juce::AudioBuffer<float> all (2, frames * size);
            all.clear();

            for (int f = 0; f < frames; ++f)
            {
                juce::FloatVectorOperations::copy (all.getWritePointer (0, f * size),
                                                   table.getBuffer (f), size);

                const float* amps = reinterpret_cast<const float*> (table.getFrequencyAmplitudes (f));
                auto* dest = all.getWritePointer (1, f * size);

                //  kNumHarmonics = 1025, not 2048: the amplitude table holds one
                //  entry per harmonic of a 2048-point frame, two lanes each.
                //  Reading it to 2048 is an out-of-bounds read that takes the
                //  whole app down on the next write (`0xC0000005`).
                const int harmonics = juce::jmin (size, vital::Wavetable::kNumHarmonics);

                for (int i = 0; i < size; ++i)
                    dest[i] = i < harmonics ? amps[2 * i] : 0.0f;
            }

            const juce::File out (juce::String::fromUTF8 (path));
            out.deleteFile();

            juce::WavAudioFormat wav;
            if (auto stream = std::unique_ptr<juce::OutputStream> (out.createOutputStream()))
            {
                std::unique_ptr<juce::AudioFormatWriter> writer (
                    wav.createWriterFor (stream.get(), 44100.0, 2, 32, {}, 0));

                if (writer != nullptr)
                {
                    stream.release();          // the writer owns it now
                    writer->writeFromAudioSampleBuffer (all, 0, all.getNumSamples());
                }
            }
        }

        void measureRenderedBands()
        {
            //  analyseLoadedPreset suspends processing and takes the processor's
            //  callback lock, which is what the `analyze` control command does -
            //  the same render, on the same footing, just asked for by a button
            //  instead of by a socket.
            //
            //  The dump is asked for here rather than at SAVE because this is the
            //  render the band numbers come from: keeping it means the wav, the
            //  preset and the numbers in the sidecar are one render, and SAVE
            //  costs nothing. A second render at SAVE time would be a second
            //  chance to differ, and then the delivered wav would not be the
            //  sound the bands describe.
            if (renderWav_ != juce::File())
                renderWav_.deleteFile();

            renderWav_ = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("errasynth-match-"
                                            + juce::String (juce::Random::getSystemRandom()
                                                                .nextInt (1 << 30))
                                            + ".wav");

            const juce::String payload = proc_.analyseLoadedPreset (2.0, midiNote(), 0.8,
                                                                   renderWav_);
            applyRenderedBands (payload);
        }

        void applyRenderedBands (const juce::String& payload)
        {
            //  Kept verbatim: the sidecar written at SAVE is this reply plus the
            //  three paths, so the numbers on disk are the numbers this page
            //  displayed rather than a second measurement of the same patch.
            renderPayload_ = payload;

            nlohmann::json doc;

            try
            {
                doc = nlohmann::json::parse (payload.toStdString());
            }
            catch (const std::exception&)
            {
                status_ = "measurement failed: the render returned nothing readable";
                repaint (footR_);
                return;
            }

            if (! doc.is_object() || ! doc.value ("ok", false) || doc.count ("bandsDb") == 0)
            {
                status_ = "measurement failed: "
                        + juce::String (doc.value ("error", std::string ("no bands")));
                repaint (footR_);
                return;
            }

            std::array<float, 8> bands { };

            for (size_t i = 0; i < bands.size() && i < doc["bandsDb"].size(); ++i)
                bands[i] = doc["bandsDb"][i].get<float>();

            setRenderedBands (bands);

            //  The one number the whole page exists for: how far the built patch
            //  is from the recording, band by band. Worst band, because an
            //  average lets one dead octave hide behind seven good ones - and
            //  named, because "49 dB off" with no band is a number a user cannot
            //  act on. Measured on this build: a period-synchronous cut of a
            //  220 Hz pluck leaves the top two bands 30-50 dB too loud, which is
            //  the splice's frame edges, not a measurement error.
            float worst = 0.0f;
            int worstBand = 0;

            for (size_t i = 0; i < bands.size(); ++i)
            {
                const float delta = std::abs (bands[i] - bandTarget_[i]);

                if (delta > worst)
                {
                    worst = delta;
                    worstBand = (int) i;
                }
            }

            worstBandDb_ = worst;
            worstBandIndex_ = worstBand;

            //  The band number is the same measurement on both branches; the
            //  sentence around it is not. L0 built no frames, and "built 0
            //  frames" would be a report of a build that never happened.
            status_ = branchIsTable_
                        ? ("built " + juce::String (frames_) + " frames  ·  worst band "
                           + juce::String (worst, 1) + " dB at B" + juce::String (worstBand + 1))
                        : ("sample branch  ·  worst band " + juce::String (worst, 1)
                           + " dB at B" + juce::String (worstBand + 1)
                           + "  ·  the recording played back, not a wavetable");
            repaint();
        }

        void savePreset()
        {
            if (! rendered_)
                return;

            const juce::String base = filePath_.isNotEmpty()
                                        ? juce::File (filePath_).getFileNameWithoutExtension()
                                        : juce::String ("sample");

            saveChooser_ = std::make_unique<juce::FileChooser> (
                "Save the built preset",
                juce::File (proc_.lastPresetDir).getChildFile (base + ".vital"),
                "*.vital;*.errasynth;*.fxp");

            const auto flags = juce::FileBrowserComponent::saveMode
                             | juce::FileBrowserComponent::canSelectFiles
                             | juce::FileBrowserComponent::warnAboutOverwriting;

            saveChooser_->launchAsync (flags, [safe = juce::Component::SafePointer (this)]
                                              (const juce::FileChooser& fc)
            {
                if (safe == nullptr)
                    return;

                const auto file = fc.getResult();

                if (file == juce::File())
                    return;

                safe->writeBundle (file);
            });
        }

        //  One result, three files. A method rather than inline in the chooser
        //  callback because the env-guarded auto-save calls the same path, and a
        //  second copy of this would be a second thing to keep in step.
        void writeBundle (const juce::File& file)
        {
            if (! proc_.savePreset (file))
            {
                status_ = "could not save " + file.getFileName();
                repaint (footR_);
                return;
            }

            //  The other two files take the preset's name, so the result is one
            //  thing on disk: x.vital, x.wav, x.match.json. The wav is the render
            //  BUILD measured, copied rather than re-rendered - see
            //  measureRenderedBands() for why that matters.
            const juce::File wavOut  = file.withFileExtension ("wav");
            const juce::File jsonOut = file.withFileExtension ("match.json");

            bool haveWav = false;
            if (renderWav_ != juce::File() && renderWav_.existsAsFile())
            {
                wavOut.deleteFile();
                haveWav = renderWav_.copyFileTo (wavOut);
            }

            nlohmann::json doc = nlohmann::json::object();

            try
            {
                doc = nlohmann::json::parse (renderPayload_.toStdString());
            }
            catch (const std::exception&)
            {
                doc = nlohmann::json::object();
            }

            if (! doc.is_object())
                doc = nlohmann::json::object();

            nlohmann::json ex;
            ex["wav"]      = wavOut.getFullPathName().toStdString();
            ex["preset"]   = file.getFullPathName().toStdString();
            ex["json"]     = jsonOut.getFullPathName().toStdString();
            ex["source"]   = filePath_.toStdString();
            ex["frames"]   = frames_;
            ex["saved"]    = true;
            ex["wav_kept"] = haveWav;
            doc["export"]  = ex;

            jsonOut.replaceWithText (juce::String (doc.dump (2)));

            status_ = haveWav
                ? "saved " + file.getFileName() + " + .wav + .match.json"
                : "saved " + file.getFileName() + " - no wav, press BUILD again";
            repaint (footR_);
        }

        // ---- skin ----------------------------------------------------------
        //  Every colour below is a ThemeColour handle resolved inside paint(),
        //  so nothing is cached and a skin change is just a repaint.
        void refreshSkinColours() override { repaint(); }

        // ---- file drop -----------------------------------------------------
        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            for (const auto& f : files)
                if (isAudioFile (f))
                    return true;

            return false;
        }

        void fileDragEnter (const juce::StringArray&, int, int) override
        {
            dragHot_ = true;
            repaint (sourceR_);
        }

        void fileDragExit (const juce::StringArray&) override
        {
            dragHot_ = false;
            repaint (sourceR_);
        }

        void filesDropped (const juce::StringArray& files, int, int) override
        {
            dragHot_ = false;

            for (const auto& f : files)
            {
                if (isAudioFile (f))
                {
                    loadFile (juce::File (f));
                    return;
                }
            }

            repaint (sourceR_);
        }

        // ---- layout --------------------------------------------------------
        void resized() override
        {
            auto r = getLocalBounds().reduced (kEdge);

            //  The two fixed rows scale with the page before they clamp. The
            //  editor's page is 776 high at its design size and this page has no
            //  scrollbar, so on a window shorter than that the bands and the
            //  buttons are what has to give - they are read at a glance, while
            //  the waveform is read at length.
            const int bandsH   = juce::jlimit (84,  kBandsH,   (int) (getHeight() * 0.19f));
            //  112 is the floor a button can be pressed at: 16 of card padding,
            //  22 of title, 12 of gaps, then three buttons of 20.
            const int actionsH = juce::jlimit (112, kActionsH, (int) (getHeight() * 0.21f));

            footR_ = r.removeFromBottom (kFootH);
            r.removeFromBottom (2);

            bandsR_ = r.removeFromBottom (bandsH);
            r.removeFromBottom (kGap);

            auto right = r.removeFromRight (kRightW);
            r.removeFromRight (kGap);

            actionsR_ = right.removeFromBottom (actionsH);
            right.removeFromBottom (kGap);
            readoutR_ = right;

            //  F0's number, laid exactly where paintReadout() would have drawn
            //  it: the first of the five rows, so the top of the card's inner
            //  area. Same arithmetic as that function - reduced by (10, 8), past
            //  the title, then one 22 px row.
            {
                auto readInner = readoutR_.reduced (10, 8);
                readInner.removeFromTop (kHeaderH + 4);
                auto f0Row = readInner.removeFromTop (22);
                f0Label_.setBounds (f0Row.removeFromRight (juce::jmin (128, f0Row.getWidth())));
            }

            //  The waveform takes the wider half: a source is read by shape,
            //  while the frame stack is read by thickness, and thickness
            //  survives being narrow.
            sourceR_ = r.removeFromLeft ((int) (r.getWidth() * 0.46f));
            r.removeFromLeft (kGap);
            tableR_ = r;

            //  Under the card's own title, not over it: the three buttons are
            //  the card's content and the title is the card's name.
            auto a = actionsR_.reduced (10, 8);
            a.removeFromTop (kHeaderH + 4);

            const int h = (a.getHeight() - 2 * 6) / 3;
            drop_ .setBounds (a.removeFromTop (h));  a.removeFromTop (6);
            build_.setBounds (a.removeFromTop (h));  a.removeFromTop (6);
            save_ .setBounds (a);
        }

        // ---- paint ---------------------------------------------------------
        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);

            //  Three colours on the page root, because this page is five drawn
            //  cards and no child components.
            //
            //  The skin designer can only offer a colour where some component
            //  recorded one, and a card painted straight into the page records
            //  nothing: measured, this region came out 4% clickable - the
            //  entire surface was a picture of a control rather than a control.
            //  The three ids below are the page's real surfaces, one each, so a
            //  click anywhere on it lands on the thing that is actually there:
            //  the cards, the waveform/band plot, the readout strips. Finer
            //  than that would need real child components, which is a bigger
            //  change than this page needs.
            ostheme::skinColour (*this, juce::ResizableWindow::backgroundColourId, kCardBg);
            ostheme::skinColour (*this, juce::Slider::backgroundColourId,          kPlotBg);
            ostheme::skinColour (*this, juce::TextEditor::backgroundColourId,      kFieldBg);

            g.fillAll (kPageBg);

            juce::Rectangle<int> inner;

            paintCard (g, sourceR_, "SOURCE", inner);
            paintWave (g, inner);

            paintCard (g, tableR_, frames_ > 0 ? "TABLE  ·  " + juce::String (frames_) + " FRAMES"
                                               : juce::String ("TABLE"), inner);
            paintStack (g, inner);

            paintCard (g, readoutR_, "READOUT", inner);
            paintReadout (g, inner);

            paintCard (g, actionsR_, "BUILD", inner);

            //  fromUTF8, not juce::String(const char*): that constructor takes
            //  ASCII and turns the middle dot into "Â·", which is exactly what it
            //  did the first time this line was written.
            juce::String bandsTitle;

            if (rendered_)
                bandsTitle = juce::String::fromUTF8 ("BANDS  \xc2\xb7  TARGET vs RENDERED  \xc2\xb7  WORST ");
            else
                bandsTitle = juce::String::fromUTF8 ("BANDS  \xc2\xb7  8-BAND LOG");

            if (rendered_)
                bandsTitle << juce::String (worstBandDb_, 1) << " dB @ B"
                           << juce::String (worstBandIndex_ + 1);

            //  Say it out loud when there was something to leave out.  The
            //  measurement runs with the user module rack bypassed (see
            //  analyseLoadedPreset): that is the only way the numbers describe
            //  the synth instead of the user's FX, but it also means the bands
            //  on this page are not the bands a user hears playing the same
            //  patch.  A page that keeps quiet about that gets argued with.
            //  Shown before BUILD as well as after - the warning is worth more
            //  arriving before the number than after it.
            if (const auto* chain = proc_.getUserModuleChain())
                if (const int modules = chain->activeModuleCount(); modules > 0)
                    bandsTitle << juce::String::fromUTF8 ("  \xc2\xb7  ")
                               << juce::String (modules) << " USER MODULE"
                               << (modules == 1 ? "" : "S") << " BYPASSED";

            paintCard (g, bandsR_, bandsTitle, inner);
            paintBands (g, inner);

            paintFoot (g, footR_);
        }

    private:
        // ---- geometry ------------------------------------------------------
        static constexpr int kEdge     = 8;
        static constexpr int kGap      = 8;
        static constexpr int kRightW   = 208;
        static constexpr int kBandsH   = 122;
        static constexpr int kActionsH = 130;
        static constexpr int kHeaderH  = 18;
        static constexpr int kFootH    = 16;
        static constexpr int kPeakCols = 1024;

        // ---- state ---------------------------------------------------------
        ErraSynthAudioProcessor& proc_;
        juce::AudioFormatManager formats_;
        std::unique_ptr<juce::FileChooser> chooser_;
        std::unique_ptr<juce::FileChooser> saveChooser_;

        juce::TextButton drop_  { "OPEN WAV" };
        juce::TextButton build_ { "BUILD PRESET" };
        juce::TextButton save_  { "SAVE PRESET" };

        //  F0's value lives in a Label rather than in paintReadout() so it can
        //  be corrected by hand; paintReadout() draws the name and this draws
        //  the number, which is why the F0 row skips its value below.
        juce::Label f0Label_;

        juce::Rectangle<int> sourceR_, tableR_, readoutR_, actionsR_, bandsR_, footR_;

        bool dragHot_ = false;

        // What the drop decoded. `srcLo_`/`srcHi_` are per-column min/max over
        // 1024 buckets, not the samples: the picture is the only consumer and a
        // 1024-entry envelope survives any window width without re-reading the
        // file on every resize.
        juce::String fileName_;
        juce::String filePath_;              // what BUILD re-reads and what SAVE is named after

        //  The render BUILD measured, kept so SAVE can deliver it. `renderPayload_`
        //  is the analysis reply verbatim, and the sidecar is that reply plus the
        //  three paths - the numbers on disk are the ones this page displayed.
        juce::File renderWav_;
        juce::String renderPayload_;
        double sr_ = 0.0, durSec_ = 0.0, peakDb_ = 0.0, rmsDb_ = 0.0, crestDb_ = 0.0;
        int channels_ = 0;
        std::vector<float> srcLo_, srcHi_;

        // Filled by setAnalysis() / setRenderedBands(). -60 dB is the floor
        // both rails are drawn against, so "no data" and "silence" look apart:
        // a rail with no data is an empty channel, a silent band is a flat one.
        std::array<float, 8> bandTarget_ {{ -60, -60, -60, -60, -60, -60, -60, -60 }};
        std::array<float, 8> bandRendered_ {{ -60, -60, -60, -60, -60, -60, -60, -60 }};
        double f0_ = 0.0, periodicity_ = 0.0, attackMs_ = 0.0, centroidHz_ = 0.0;
        //  What BUILD cuts at, in samples at the file's own rate. Taken from the
        //  analysis (`periods`), or recomputed from f0_ once the user edits it.
        double periodSamples_ = 0.0;
        double analysedRate_ = 44100.0;
        int frames_ = 0;
        int predictedFrames_ = 0;            // what the cut will make, before BUILD
        float worstBandDb_ = -1.0f;          // -1 = not measured yet
        int worstBandIndex_ = 0;
        bool analysed_ = false, rendered_ = false;
        bool f0Edited_ = false;              // true once the number came from the user
        bool armed_ = false;                 // BUILD is waiting for its second press
        bool autoBuild_ = false;             // ERRA_SYNTH_MATCH_BUILD: press BUILD itself
        bool autoSaved_ = false;             // ERRA_SYNTH_MATCH_SAVE: press SAVE itself

        juce::String branch_ { "AWAITING ANALYSIS" };
        bool branchIsTable_ = false;

        juce::String patchName_;
        juce::String status_;

        //  What this page last put into the engine, and what the engine called
        //  itself immediately afterwards. Together they answer one question:
        //  is what is loaded now this page's own output? See hasSomethingToLose.
        //
        //  patchName_ is kept current by ErraSynthEditor's tick, which calls
        //  syncFromEngine - so a preset loaded through the browser, the top bar
        //  or a host project reaches this page without it polling anything.
        juce::String builtFrom_;             // source path of the last build here
        juce::String builtPatchName_;        // preset name the build left behind

        //  One worker, owned by the page. JUCE has no ThreadPool singleton, and
        //  a shared one would not be right here anyway: the only job on it is
        //  this page's analysis, and the pool's destructor waiting for it is
        //  exactly the guarantee that makes closing the editor safe.
        juce::ThreadPool analysisPool_ { 1 };

        // ---- helpers -------------------------------------------------------
        //  The cut's window, from the tracker's per-frame periods. Median rather
        //  than mean: one bad frame at the attack should not decide the window
        //  for the other 256.
        static double medianPeriod (const std::vector<float>& periods)
        {
            if (periods.empty())
                return 0.0;

            std::vector<float> sorted (periods);
            std::sort (sorted.begin(), sorted.end());
            return (double) sorted[sorted.size() / 2];
        }

        //  The one pooled job this page uses: a named unit of work with no
        //  reference to the page in it. What comes back goes through the
        //  SafePointer in the caller's lambda, which is what makes closing the
        //  editor mid-measurement a non-event.
        class MatchJob : public juce::ThreadPoolJob
        {
        public:
            MatchJob (const juce::String& name, std::function<void()> work)
                : juce::ThreadPoolJob (name), work_ (std::move (work)) {}

            JobStatus runJob() override
            {
                if (shouldExit())
                    return jobHasFinished;

                work_();
                return jobHasFinished;
            }

        private:
            std::function<void()> work_;
        };

        //  The note the built patch is measured at, and the note the recording
        //  claims to be. Clamped to where a wavetable actually has content: a
        //  hand-set 4000 Hz would otherwise be measured two octaves above the
        //  table's own band split.
        int midiNote() const
        {
            if (f0_ <= 0.0)
                return 60;

            return juce::jlimit (12, 108,
                                 (int) std::lround (69.0 + 12.0 * std::log2 (f0_ / 440.0)));
        }

        //  The confirmation times out on its own: a button left saying
        //  "CONFIRM REPLACE" an hour later is a button that lies about what the
        //  next press will do.
        void timerCallback() override
        {
            armed_ = false;
            refreshBuildButtonText();
            stopTimer();
        }

        void refreshF0Label()
        {
            //  " Hz" is part of the text because a bare number in a readout full
            //  of units is a number that gets misread. getDoubleValue() parses
            //  the leading number and stops at the space, so committing an
            //  edited "221.5 Hz" still reads 221.5.
            f0Label_.setVisible (analysed_);
            f0Label_.setText (analysed_ ? juce::String (f0_, 2) + " Hz" : juce::String(),
                              juce::dontSendNotification);
        }

        static bool isAudioFile (const juce::String& path)
        {
            return path.endsWithIgnoreCase (".wav")
                || path.endsWithIgnoreCase (".aif")
                || path.endsWithIgnoreCase (".aiff")
                || path.endsWithIgnoreCase (".flac");
        }

        void chooseFile()
        {
            chooser_ = std::make_unique<juce::FileChooser> ("Pick audio to turn into a patch",
                                                            juce::File(), "*.wav;*.aif;*.aiff;*.flac");
            chooser_->launchAsync (juce::FileBrowserComponent::openMode
                                     | juce::FileBrowserComponent::canSelectFiles,
                                   [this] (const juce::FileChooser& fc)
                                   {
                                       const auto f = fc.getResult();
                                       if (f.existsAsFile())
                                           loadFile (f);
                                   });
        }

        //  Decodes the first 30 s of a file to draw it, then hands the file to
        //  the analyser. The 30 s cap is the *picture's* only - the measurement
        //  reads the file itself, so what the READOUT says is what `sample info`
        //  says about that file, not about the part the waveform happens to show.
        void loadFile (const juce::File& f)
        {
            srcLo_.clear();
            srcHi_.clear();
            analysed_ = false;
            rendered_ = false;
            f0Edited_ = false;
            frames_   = 0;
            predictedFrames_ = 0;
            periodSamples_   = 0.0;
            worstBandDb_ = -1.0f;
            filePath_ = f.getFullPathName();
            branch_   = "AWAITING ANALYSIS";
            build_.setEnabled (false);
            save_ .setEnabled (false);
            bandTarget_.fill (-60.0f);
            bandRendered_.fill (-60.0f);
            refreshF0Label();

            std::unique_ptr<juce::AudioFormatReader> reader (formats_.createReaderFor (f));

            if (reader == nullptr || reader->lengthInSamples <= 0)
            {
                status_ = "unreadable: " + f.getFileName();
                fileName_.clear();
                filePath_.clear();
                repaint();
                return;
            }

            const double sr = reader->sampleRate > 0.0 ? reader->sampleRate : 44100.0;
            const auto cap = (juce::int64) juce::jmin ((double) reader->lengthInSamples, sr * 30.0);
            const int n = (int) juce::jmax<juce::int64> (1, cap);

            juce::AudioBuffer<float> buf ((int) juce::jmax (1u, reader->numChannels), n);
            reader->read (&buf, 0, n, 0, true, true);

            std::vector<float> mono ((size_t) n, 0.0f);
            const int chans = buf.getNumChannels();

            for (int c = 0; c < chans; ++c)
            {
                const auto* s = buf.getReadPointer (c);
                for (int i = 0; i < n; ++i)
                    mono[(size_t) i] += s[i] / (float) chans;
            }

            double sumSq = 0.0, peak = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double v = mono[(size_t) i];
                sumSq += v * v;
                peak = juce::jmax (peak, std::abs (v));
            }

            const double rms = std::sqrt (sumSq / (double) n);

            fileName_ = f.getFileName();
            sr_       = sr;
            channels_ = chans;
            durSec_   = (double) reader->lengthInSamples / sr;
            peakDb_   = juce::Decibels::gainToDecibels (peak, -100.0);
            rmsDb_    = juce::Decibels::gainToDecibels (rms, -100.0);
            crestDb_  = peakDb_ - rmsDb_;

            srcLo_.assign ((size_t) kPeakCols, 0.0f);
            srcHi_.assign ((size_t) kPeakCols, 0.0f);

            for (int c = 0; c < kPeakCols; ++c)
            {
                const int a = (int) ((juce::int64) c * n / kPeakCols);
                const int b = juce::jmax (a + 1, (int) ((juce::int64) (c + 1) * n / kPeakCols));
                float lo = 0.0f, hi = 0.0f;

                for (int i = a; i < b && i < n; ++i)
                {
                    lo = juce::jmin (lo, mono[(size_t) i]);
                    hi = juce::jmax (hi, mono[(size_t) i]);
                }

                srcLo_[(size_t) c] = lo;
                srcHi_[(size_t) c] = hi;
            }

            status_ = juce::String (juce::roundToInt (durSec_ * 1000.0)) + " ms  ·  "
                    + juce::String (chans) + " ch  ·  " + juce::String (juce::roundToInt (sr_)) + " Hz";
            repaint();

            //  The picture is already on screen by the time the measurement
            //  lands, which is the point of the split: a long file shows its
            //  waveform immediately and its numbers a moment later.
            requestAnalysis (f);
        }

        //  The card every panel sits in. `inner` comes back as the area under
        //  the title, which is what each painter draws into.
        void paintCard (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title,
                        juce::Rectangle<int>& inner) const
        {
            if (r.isEmpty())
            {
                inner = {};
                return;
            }

            const auto rf = r.toFloat();
            g.setColour (kCardBg);
            g.fillRoundedRectangle (rf, 6.0f);
            g.setColour (kBorder.withAlpha (0.5f));
            g.drawRoundedRectangle (rf.reduced (0.5f), 6.0f, 1.0f);

            inner = r.reduced (10, 8);
            auto head = inner.removeFromTop (kHeaderH);
            inner.removeFromTop (4);

            g.setFont (labelFont (metrics::kFontCaption));
            g.setColour (kOffText.withAlpha (0.8f));
            g.drawText (title, head, juce::Justification::centredLeft, false);
        }

        void paintWave (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            const auto rf = area.toFloat();
            g.setColour (kPlotBg);
            g.fillRoundedRectangle (rf, 4.0f);

            const float mid = rf.getCentreY();
            g.setColour (kBorder.withAlpha (0.45f));
            g.fillRect (juce::Rectangle<float> (rf.getX(), mid, rf.getWidth(), 1.0f));

            if (srcLo_.empty())
            {
                g.setFont (labelFont (metrics::kFontTitle));
                g.setColour (kOffText.withAlpha (dragHot_ ? 0.95f : 0.42f));
                g.drawText (dragHot_ ? "DROP IT" : "DROP A WAV",
                            area, juce::Justification::centred, false);
                return;
            }

            const int w = juce::jmax (1, area.getWidth());
            const float half = rf.getHeight() * 0.46f;

            g.setColour (kAccentOsc.base.withAlpha (0.85f));

            juce::Path p;
            for (int x = 0; x < w; ++x)
            {
                const int c0 = (int) ((juce::int64) x * kPeakCols / w);
                const int c1 = juce::jmax (c0 + 1, (int) ((juce::int64) (x + 1) * kPeakCols / w));

                float lo = 0.0f, hi = 0.0f;
                for (int c = c0; c < c1 && c < kPeakCols; ++c)
                {
                    lo = juce::jmin (lo, srcLo_[(size_t) c]);
                    hi = juce::jmax (hi, srcHi_[(size_t) c]);
                }

                p.addRectangle (rf.getX() + (float) x, mid - hi * half,
                                1.0f, juce::jmax (1.0f, (hi - lo) * half));
            }
            g.fillPath (p);

            //  The numbers the drop itself can be trusted to produce. f0 and the
            //  periodicity verdict are *not* here on purpose - see the banner.
            g.setFont (valueFont (metrics::kFontCaption));
            g.setColour (kBodyText.withAlpha (0.72f));
            g.drawText (juce::String (peakDb_, 1) + " dBFS   ·   rms " + juce::String (rmsDb_, 1)
                          + "   ·   crest " + juce::String (crestDb_, 1),
                        area.reduced (8, 6), juce::Justification::topLeft, false);

            g.setColour (kOffText.withAlpha (0.7f));
            g.drawText (fileName_, area.reduced (8, 6), juce::Justification::bottomLeft, true);
        }

        //  The table as a stack of frames in perspective. Empty, it still draws
        //  the stack: the page has to show what it *will* show, so the layout can
        //  be judged before the data exists.
        void paintStack (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            const auto rf = area.toFloat();
            g.setColour (kPlotBg);
            g.fillRoundedRectangle (rf, 4.0f);

            const int shown = frames_ > 0 ? frames_ : 65;
            const float dy = (rf.getHeight() - 30.0f) / (float) juce::jmax (1, shown);
            const float dx = juce::jmin (0.6f, 34.0f / (float) juce::jmax (1, shown));

            for (int i = shown - 1; i >= 0; --i)
            {
                const float t   = (float) i / (float) juce::jmax (1, shown - 1);
                const float y   = rf.getBottom() - 12.0f - i * dy;
                const float off = i * dx;
                const float x0  = rf.getX() + 10.0f + off;
                const float x1  = rf.getRight() - 10.0f + off * 0.35f;
                const float a   = frames_ > 0 ? 0.18f + 0.55f * t : 0.10f + 0.22f * t;

                g.setColour (kAccentOsc.base.withAlpha (a));
                g.drawLine (x0, y, x1, y, frames_ > 0 ? 1.2f : 1.0f);
            }

            if (frames_ <= 0)
            {
                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (kOffText.withAlpha (0.35f));
                g.drawText ("no table cut yet", area.reduced (10, 8),
                            juce::Justification::centred, false);
            }
        }

        void paintReadout (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            struct Row { const char* label; juce::String value; };

            //  The F0 row's value is the editable Label, not text drawn here -
            //  see resized(), which lays it over exactly this rectangle.
            const std::array<Row, 5> rows {{
                { "F0",          juce::String() },
                { "PERIODICITY", analysed_ ? juce::String (periodicity_, 2)          : juce::String ("--") },
                { "ATTACK",      analysed_ ? juce::String (attackMs_, 1) + " ms"     : juce::String ("--") },
                { "CENTROID",    analysed_ ? juce::String (juce::roundToInt (centroidHz_)) + " Hz"
                                                                                    : juce::String ("--") },
                { "FRAMES",      frames_ > 0 ? juce::String (frames_)                : juce::String ("--") },
            }};

            auto r = area;
            const int rowH = 22;

            for (const auto& row : rows)
            {
                auto line = r.removeFromTop (rowH);

                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (kOffText.withAlpha (0.7f));
                g.drawText (row.value.isEmpty() && f0Edited_ ? juce::String ("F0  ·  HAND")
                                                             : juce::String (row.label),
                            line, juce::Justification::centredLeft, false);

                if (row.value.isEmpty())
                    continue;

                g.setFont (valueFont (metrics::kFontTitle));
                g.setColour (kBodyText.withAlpha (0.92f));
                g.drawText (row.value, line, juce::Justification::centredRight, false);
            }

            //  The verdict, at the foot of the readout: which branch was taken
            //  and why. This is the one line that has to be unmissable, because
            //  "it chose the sample branch" is the explanation a user needs when
            //  the result is not what they hoped for.
            auto pill = r.removeFromBottom (26).reduced (0, 3).toFloat();
            if (pill.getHeight() <= 0.0f)
                return;

            const auto tint = branchIsTable_ ? kAccentEngine.base : kAccentOsc.base;
            g.setColour (tint.withAlpha (analysed_ ? 0.16f : 0.07f));
            g.fillRoundedRectangle (pill, 4.0f);
            g.setColour (tint.withAlpha (analysed_ ? 0.55f : 0.22f));
            g.drawRoundedRectangle (pill.reduced (0.5f), 4.0f, 1.0f);

            g.setFont (valueFont (metrics::kFontCaption));
            g.setColour (tint.withAlpha (analysed_ ? 0.95f : 0.45f));
            g.drawText (branch_, pill.toNearestInt(), juce::Justification::centred, false);
        }

        //  One rail: filled from the bottom against a -60..0 dB scale, so a
        //  shorter rail is a quieter band and the two are compared by length.
        static void drawRail (juce::Graphics& g, juce::Rectangle<float> r, float db, juce::Colour c)
        {
            if (r.getWidth() < 1.0f || r.getHeight() < 1.0f)
                return;

            g.setColour (kBorder.withAlpha (0.3f));
            g.fillRoundedRectangle (r, 2.0f);

            const float t = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            if (t <= 0.001f)
                return;

            const float h = r.getHeight() * t;
            g.setColour (c);
            g.fillRoundedRectangle (r.withHeight (h).withY (r.getBottom() - h), 2.0f);
        }

        void paintBands (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            const auto rf = area.toFloat();
            g.setColour (kPlotBg);
            g.fillRoundedRectangle (rf, 4.0f);

            const int n = (int) bandTarget_.size();
            const float colW = rf.getWidth() / (float) n;

            for (int i = 0; i < n; ++i)
            {
                const float x = rf.getX() + i * colW;
                auto cell = juce::Rectangle<float> (x + 5.0f, rf.getY() + 6.0f,
                                                   colW - 10.0f, rf.getHeight() - 28.0f);

                //  Side by side rather than overlaid: the question a user asks
                //  is a difference, and a difference is read as two lengths.
                auto left  = cell.removeFromLeft (cell.getWidth() * 0.5f).reduced (1.0f, 0.0f);
                auto right = cell.reduced (1.0f, 0.0f);

                drawRail (g, left,  bandTarget_[i],   kAccentEngine.base.withAlpha (0.7f));
                drawRail (g, right, bandRendered_[i], kAccentOsc.base.withAlpha (0.9f));

                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (kOffText.withAlpha (0.6f));
                g.drawText ("B" + juce::String (i + 1),
                            juce::Rectangle<float> (x, rf.getBottom() - 17.0f, colW, 14.0f).toNearestInt(),
                            juce::Justification::centred, false);
            }
        }

        void paintFoot (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            g.setFont (labelFont (metrics::kFontCaption));

            juce::String left = status_.isNotEmpty()
                                  ? status_
                                  : (rendered_ ? juce::String ("bands compared")
                                               : juce::String ("drop a wav anywhere on this page"));

            g.setColour (kOffText.withAlpha (0.65f));
            g.drawText (left, area, juce::Justification::centredLeft, true);

            if (patchName_.isNotEmpty())
            {
                g.setColour (kOffText.withAlpha (0.5f));
                g.drawText ("loaded: " + patchName_, area, juce::Justification::centredRight, true);
            }
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MatchPage)
    };
}
