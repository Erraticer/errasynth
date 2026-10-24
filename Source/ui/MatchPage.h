#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ControlWidgets.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "PluginProcessor.h"
#include "../MatchInput.h"          // decode + 16 kHz resample: what the engine eats
#include "../MatchTable.h"          // one 2048-point cycle -> osc 0's wavetable
#include "../SampleAnalyzer.h"      // ossample::analyzeFile: the analyser `sample info` runs
#include "../SynthMatch/MatchEngine.h"   // ossm::runMatch: the Syntheon chain
#include "../SynthMatch/PresetWriter.h"   // init.vital + 7 values -> the .vital we save
#include "json/json.h"              // the nlohmann json vendored with vital

// ============================================================================
//  MATCH — a piece of recorded audio becomes a patch.
//
//  What this page is now
//  ---------------------
//  It used to be five panels and a search: SOURCE, CONVERT, TABLE, BANDS and a
//  GROW tree that filled the synthetic parameter space looking for something
//  closer than the cut. That search is gone, and so is everything the cut used
//  to be (vital's own audio-file converters, a frame stack, a table-plan strip,
//  a thirteen-gene genome). What replaced it is one engine - Syntheon's
//  wavetable model - and the whole page is now the story of that one engine:
//
//      SOURCE   what did I give it          — the waveform, and its numbers
//      CONVERT  what happened, and what now — one sentence, three ranked buttons
//      TABLE    what did it make of it      — the 2048-point cycle it cut
//      READOUT  what did it decide          — pitch, period, ADSR, onsets
//      BANDS    how close did it get        — 8 log bands, target vs rendered
//
//  Why the table is one frame and not 257
//  --------------------------------------
//  A wavetable frame is one cycle. The old route produced 257 frames because it
//  walked the recording window by window; Syntheon cuts *one* period, resamples
//  it to 2048 points and normalises it, which is the single cycle that best
//  describes the sound. Drawing 2048 points on their own is therefore the whole
//  picture - a stack of 257 near-identical frames was a picture of the cutter,
//  not of the sound.
//
//  Why the bands are still here
//  ----------------------------
//  "Did the synth end up with the same sound" is the only question the page
//  exists to answer, and the answer is a measurement: the recording's eight log
//  bands against the eight the built patch actually renders. Both sides come
//  from existing commands (`sample info` and `analyze`), so the page, the
//  control port and the CLI can never disagree about a file.
//
//  What runs where
//  ---------------
//  Decoding, resampling and inference are all off the message thread. The job
//  returns one struct - the picture, the bands, and the engine's answer - and
//  the page draws it. A second drop during the first one's measurement is
//  discarded by path, because the path is the identity the page displays.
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
            //  Without this every drop answers "not readable": createReaderFor
            //  walks a registry that starts empty, and no format registers
            //  itself. The old page did it in the same place, which is why the
            //  omission only showed up after the rewrite.
            formats_.registerBasicFormats();

            build_.setEnabled (false);
            save_ .setEnabled (false);
            build_.setTooltip ("Waiting for the engine.");
            save_ .setTooltip ("Writes the preset, its wav and a match report.");

            //  One action per rank, and only one of them is filled: OPEN WAV is
            //  what starts the conversion, the other two are a copy-out and a
            //  re-run. Heights in resized() say the same thing again, so the
            //  hierarchy survives a skin with no accent colour worth filling.
            //  Which of the three holds the accent moves with the page's state;
            //  refreshActionRank() owns that, here and after every outcome.
            refreshActionRank();

            drop_.onClick  = [this] { chooseFile(); };
            build_.onClick = [this] { buildPreset (false); };
            save_ .onClick = [this] { savePreset(); };

            addAndMakeVisible (drop_);
            addAndMakeVisible (build_);
            addAndMakeVisible (save_);

            //  ERRA_SYNTH_MATCH_QUICK=0 disables the conversion-on-drop path;
            //  the verification harnesses set it so a run cannot silently also
            //  land a file in the user's library.
            if (const char* quick = std::getenv ("ERRA_SYNTH_MATCH_QUICK"))
                quickMode_ = juce::String (quick) != "0";

            autoBuild_ = std::getenv ("ERRA_SYNTH_MATCH_BUILD") != nullptr;
        }

        // ---- the editor's timer ---------------------------------------------
        //  Reads the loaded patch's name for "is what is loaded this page's own
        //  output" and nothing else. Everything else changes when the user acts.
        void syncFromEngine()
        {
            auto now = proc_.engine().getPresetName();
            if (now == patchName_)
                return;

            patchName_ = now;
            repaint (footR_); repaint (statusR_);
        }

        // ---- the seam the control port drives --------------------------------
        void setSource (const juce::String& path)
        {
            loadFile (juce::File (path));
        }

        /** Whether the page repairs the input before the engine sees it.

            On for a person, off for a measurement. Both knobs it drives are
            repairs of upstream behaviour, not ports of it - see
            MatchOptions::trimLeadingSilence and ::extendToWindowLength - so
            leaving them on would make this page disagree with the native engine
            on exactly the material the alignment gate checks. The gate turns
            them off; the drop gesture leaves them on, because a recording with
            a tenth of a second of room tone in front of it is an ordinary
            recording, not a broken one. */
        void setProductInputShaping (bool on) { productInputShaping_ = on; }

        /** The BUILD button, pressable from the control port.
            A wrapper rather than a public definition: the body lives with the
            rest of the conversion, and what a caller outside this page needs is
            one verb, not the option struct the page will grow next. */
        void buildPreset (bool force) { buildInternal (force); }

        /** SAVE, without the file chooser.
            The chooser is the one part of SAVE a harness cannot drive - it is a
            modal window owned by the message thread - so the writing half is
            exposed on its own. Same call the button makes once it has a path.
            Returns false when there is nothing built to write. */
        bool saveBundle (const juce::File& file)
        {
            if (! rendered_ || match_.wavetable.empty())
                return false;

            writeBundle (file, false);
            return true;
        }

        // ---- what the control port reads back --------------------------------
        //  One snapshot rather than a getter per field, because the fields are
        //  only meaningful together: "armed" means nothing without the button
        //  label it changed, and a pitch with no period beside it cannot say
        //  whether the cut was sane.
        nlohmann::json describe() const
        {
            nlohmann::json b = nlohmann::json::object();

            b["source"]   = filePath_.toStdString();
            b["analysed"] = analysed_;
            b["rendered"] = rendered_;
            b["armed"]    = armed_;
            b["button"]   = build_.getButtonText().toStdString();
            b["status"]   = status_.toStdString();
            b["builtFrom"] = builtFrom_.toStdString();
            b["patch"]    = patchName_.toStdString();

            //  The five regions, as the page laid them out. A layout bug is
            //  invisible from the numbers above - a card with an empty rectangle
            //  and a card that was never painted read the same - and the window
            //  this runs in cannot be trusted to be the size the page assumed.
            const auto rectOf = [] (const juce::Rectangle<int>& r)
            {
                return nlohmann::json { { "x", r.getX() }, { "y", r.getY() },
                                        { "w", r.getWidth() }, { "h", r.getHeight() } };
            };

            b["layout"] = {
                { "page",    rectOf (getLocalBounds()) },
                { "source",  rectOf (sourceR_) },
                { "table",   rectOf (tableR_) },
                { "convert", rectOf (actionsR_) },
                { "readout", rectOf (readoutR_) },
                { "bands",   rectOf (bandsR_) },
                { "foot",    rectOf (footR_) }
            };

            //  `f0` is kept as the key the older harnesses read. It is the
            //  table's own pitch - the number the cut was measured at - and
            //  `pitch` is the same value under the name the card uses.
            b["f0"]     = match_.tablePitchHz;
            b["pitch"]  = match_.tablePitchHz;
            b["period"] = match_.periodSamples;
            b["note"]   = midiNote();

            b["attackMs"]  = match_.attackSec * 1000.0;
            b["decayMs"]   = match_.decaySec * 1000.0;
            b["sustain"]   = match_.sustain;
            b["onsetCount"] = (int) match_.onsets.size();
            b["onsets"]    = match_.onsets;
            b["trimmedSamples"] = match_.trimmedSamples;
            b["extendedSamples"] = match_.extendedSamples;
            b["inputShaping"]   = productInputShaping_;
            b["sampleCount"]    = match_.sampleCount;

            b["tablePoints"] = (int) match_.wavetable.size();
            b["tableFrames"] = tableInstalled_ ? 1 : 0;
            b["tablePitch"]  = tablePitchHz_;
            b["tablePeak"]   = tablePeak_;
            b["tableRms"]    = tableRms_;

            b["silent"] = match_.tableSilent;
            b["stable"] = match_.stableRunFound;

            //  Not `ok ? "" : error`. The engine can finish the analysis and
            //  still fail to produce a table - a missing model file is exactly
            //  that: pitch, onsets and the ADSR are all fine, and only the cut
            //  has nothing to cut from. Reporting "" there left a caller who
            //  reads engineError believing the engine was healthy.
            b["engineError"] = match_.error;

            b["worstBandDb"] = worstBandDb_;
            b["worstBand"]   = worstBandIndex_ + 1;

            return b;
        }

    private:
        // ---- geometry -------------------------------------------------------
        static constexpr int kEdge     = 8;
        static constexpr int kGap      = 8;
        static constexpr int kRightW   = 208;
        static constexpr int kHeaderH  = 18;
        static constexpr int kFootH    = 16;
        static constexpr int kPeakCols = 1024;

        //  The CONVERT card: a status block and three ranked buttons. 176 is
        //  the floor, where the sentence drops to two lines; the three button
        //  heights are the ranks - 32 is a primary action under a finger, 26 a
        //  real button, 22 a row that happens to be pressable.
        static constexpr int kActionsH   = 196;
        static constexpr int kActionsMin = 176;
        static constexpr int kPrimaryH   = 32;
        static constexpr int kSecondaryH = 26;
        static constexpr int kTertiaryH  = 22;

        static constexpr int kBandMinH = 96;
        static constexpr int kBandMaxH = 150;

        // ---- state ----------------------------------------------------------
        ErraSynthAudioProcessor& proc_;
        std::unique_ptr<juce::FileChooser> chooser_;
        std::unique_ptr<juce::FileChooser> saveChooser_;

        juce::TextButton drop_  { "OPEN WAV" };
        juce::TextButton build_ { "BUILD PRESET" };
        //  "AS", because by the time this is pressable the conversion has
        //  already written its default copy - what this button does is choose a
        //  second destination.
        juce::TextButton save_  { "SAVE AS..." };

        juce::Rectangle<int> sourceR_, tableR_, readoutR_, actionsR_, bandsR_, footR_, statusR_;

        bool dragHot_ = false;

        juce::String fileName_;
        juce::String filePath_;

        // ---- the source, as read --------------------------------------------
        osmatch::SourceAudio src_;
        std::vector<float> srcLo_, srcHi_;

        // ---- the engine's answer --------------------------------------------
        ossm::MatchResult match_;
        std::array<float, 8> bandTarget_ {{ -60, -60, -60, -60, -60, -60, -60, -60 }};
        std::array<float, 8> bandRendered_ {{ -60, -60, -60, -60, -60, -60, -60, -60 }};

        //  The table as it was installed, not as it was inferred: `runMatch`
        //  returns the cycle, but what the patch plays is what the creator
        //  rendered, and postProcess (DC removal + span normalisation) is
        //  allowed to move it. These three are read back from the table the
        //  engine actually holds.
        bool  tableInstalled_ = false;

        /** See setProductInputShaping: on for the drop gesture, off for the
            alignment gate. */
        bool  productInputShaping_ = true;
        float tablePeak_ = 0.0f;
        float tableRms_  = 0.0f;
        double tablePitchHz_ = 0.0;

        float worstBandDb_ = -1.0f;          // -1 = not measured yet
        int   worstBandIndex_ = 0;

        bool analysed_ = false, rendered_ = false;
        bool armed_    = false;              // BUILD is waiting for its second press
        bool autoBuild_ = false;             // ERRA_SYNTH_MATCH_BUILD: press BUILD itself
        bool autoSaved_ = false;             // the quick path has run once for this file
        bool quickMode_ = true;              // drop-to-preset

        juce::String status_;

        juce::File renderWav_;
        juce::String renderPayload_;

        //  What this page last put into the engine, and what the engine called
        //  itself immediately afterwards. Together they answer one question: is
        //  what is loaded now this page's own output? See hasSomethingToLose.
        juce::String patchName_;
        juce::String builtFrom_;
        juce::String builtPatchName_;

        juce::ThreadPool analysisPool_ { 1 };

        // ====================================================================
        //  the conversion
        // ====================================================================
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
                                                            juce::File(),
                                                            "*.wav;*.aif;*.aiff;*.flac");
            chooser_->launchAsync (juce::FileBrowserComponent::openMode
                                     | juce::FileBrowserComponent::canSelectFiles,
                                   [this] (const juce::FileChooser& fc)
                                   {
                                       const auto f = fc.getResult();
                                       if (f.existsAsFile())
                                           loadFile (f);
                                   });
        }

        /** The one pooled job this page uses: a named unit of work with no
            reference to the page in it. What comes back goes through the
            SafePointer in the caller's lambda, which is what makes closing the
            editor mid-measurement a non-event. */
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

        /** Everything one conversion produces, carried across the thread hop. */
        struct Outcome
        {
            osmatch::SourceAudio audio;
            ossample::Analysis    analysis;
            ossm::MatchResult     match;
            bool                  engineRan = false;
        };

        void loadFile (const juce::File& f)
        {
            resetForNewSource();

            std::unique_ptr<juce::AudioFormatReader> probe (formats_.createReaderFor (f));

            if (probe == nullptr || probe->lengthInSamples <= 0)
            {
                status_ = "not readable: " + f.getFileName();
                fileName_.clear();
                filePath_.clear();
                repaint();
                return;
            }

            fileName_ = f.getFileName();
            filePath_ = f.getFullPathName();
            status_   = "reading " + fileName_ + " ...";
            repaint (footR_); repaint (statusR_);

            const juce::String path = filePath_;
            const bool shaping = productInputShaping_;
            juce::Component::SafePointer<MatchPage> safe (this);

            analysisPool_.addJob (new MatchJob ("match-convert", [safe, path, shaping]
            {
                Outcome out;
                const juce::File file (path);

                out.audio    = osmatch::readSource (file);
                out.analysis = ossample::analyzeFile (file);

                if (out.audio.ok && ! out.audio.mono16k.empty())
                {
                    ossm::MatchOptions options;
                    options.trimLeadingSilence    = shaping;
                    options.extendToWindowLength  = shaping;
                    options.cutAtAbsoluteMinimum  = shaping;

                    out.engineRan = ossm::runMatch (out.audio.mono16k.data(),
                                                    (int) out.audio.mono16k.size(),
                                                    options, out.match);
                }

                juce::MessageManager::callAsync ([safe, out]
                {
                    if (auto* page = safe.getComponent())
                        page->applyOutcome (out);
                });
            }), true);
        }

        void resetForNewSource()
        {
            src_ = osmatch::SourceAudio{};
            srcLo_.clear();
            srcHi_.clear();
            match_ = ossm::MatchResult{};
            analysed_ = false;
            rendered_ = false;
            autoSaved_ = false;
            tableInstalled_ = false;
            tablePeak_ = 0.0f;
            tableRms_  = 0.0f;
            tablePitchHz_ = 0.0;
            worstBandDb_ = -1.0f;
            bandTarget_.fill (-60.0f);
            bandRendered_.fill (-60.0f);
            build_.setEnabled (false);
            save_ .setEnabled (false);
            refreshActionRank();
        }

        /** Which of the three buttons carries the accent.
            OPEN WAV owns it until a table exists, because converting is the
            only thing to do. Once one does, the next thing anyone wants is the
            preset out of the page - so the accent moves to SAVE AS and OPEN WAV
            drops back to a plain field. Before this the page looked the same
            before and after a successful drop; and BUILD, the button that
            actually renders, was kOffText on kPlotBg - measured 6.5 levels of
            contrast against its own background, i.e. it read as disabled while
            live. "Quiet" is a background here, not a text colour.
        */
        void refreshActionRank()
        {
            auto rank = [this] (juce::TextButton& b, bool filled)
            {
                ostheme::skinColour (b, juce::TextButton::buttonColourId,
                                     filled ? kAccentOsc.base : kFieldBg, 1.0f);
                ostheme::skinColour (b, juce::TextButton::textColourOffId,
                                     filled ? kHeadingText : kBodyText, 1.0f);
            };

            rank (drop_, ! analysed_);      // converting is the only move with no table
            rank (save_, rendered_);        // and copying out is the only move with one

            ostheme::skinColour (build_, juce::TextButton::buttonColourId,    kPlotBg,  1.0f);
            ostheme::skinColour (build_, juce::TextButton::textColourOffId,   kBodyText, 1.0f);
        }

        /** What a person reads when the engine answers "no".
            `error` is the stage's own string, and the control port reports it
            verbatim because it is a stable identifier. It also names the
            symptom rather than the next step, and every one of the four
            refusals used to arrive on screen as the same grey sentence.

            The branch is on counters the engine already fills, not on the
            text: `sampleCount` is set before the pitch stage, `crepeFrames`
            after it, and the cut leaves `tablePitchHz` / `periodSamples`
            behind when it refuses. String-matching "no pitch" would also
            match the word inside a future message.
        */
        static juce::String describeFailure (const ossm::MatchResult& m)
        {
            if (m.error.empty())
                return "the engine could not run on this file";

            //  Nothing reached the analysis window: silent, or shorter than
            //  the trim's first window.
            if (m.sampleCount <= 0)
                return "nothing audible in this file - record the note again";

            //  CREPE never produced a frame: the model, the runtime or the
            //  16 kHz conversion is missing. Not a property of the material,
            //  so it has to say so.
            if (m.crepeFrames <= 0)
                return "engine unavailable: " + juce::String (m.error);

            //  The cut had no period to work with. A drum hit is how most
            //  people arrive here: its pitch sweeps a fifth in ~50 ms, so no
            //  single cycle stands for it.
            if (! (m.tablePitchHz > 0.0))
                return "no steady pitch - a drum hit has none. Try a held "
                       "note: bass, lead, keys, voice.";

            if (m.periodSamples <= 1)
                return "the detected period is longer than the file - record "
                       "more of the note";

            //  A period was found and cut, and everything in it is one value.
            //  Happens when the stable run sits inside the lead-in silence: the
            //  cut is then a flat line, which normalises to a silent table. The
            //  old code reported success here and built a preset that made no
            //  sound.
            if (m.tableSilent)
                return "the cut landed on silence - start the recording on the "
                       "note itself";

            return "no wavetable: " + juce::String (m.error);
        }

        void applyOutcome (const Outcome& out)
        {
            //  A second drop while the first was still measuring: the answer is
            //  about a file nobody is looking at any more. Matched on the path
            //  rather than a counter, because the path is the identity the page
            //  displays.
            if (out.analysis.file.isNotEmpty() && out.analysis.file != filePath_)
                return;

            if (! out.audio.ok)
            {
                status_ = out.audio.error == "unreadable"
                            ? "not readable: " + fileName_
                            : "could not read " + fileName_;
                repaint();
                return;
            }

            src_ = out.audio;

            //  The target bands are the analyser's, unchanged from before: this
            //  is the same measurement `sample info` prints, so the page and the
            //  CLI cannot disagree about a file.
            bandTarget_ = out.analysis.targetDb;

            buildWaveformPeaks();

            if (! out.engineRan)
            {
                //  The result still has to be kept, or `describe()` keeps
                //  reporting the previous file: engineError comes from
                //  match_.error, and leaving match_ untouched meant a missing
                //  model file reported ok / engineError "" to the control port
                //  while the page itself said "model file missing".
                match_ = out.match;
                analysed_ = false;
                status_ = describeFailure (out.match);
                build_.setEnabled (false);
                build_.setTooltip ("There is no cycle to cut from this recording.");
                refreshActionRank();
                repaint();
                return;
            }

            match_ = out.match;
            analysed_ = true;
            tablePitchHz_ = match_.tablePitchHz;

            build_.setEnabled (true);
            build_.setTooltip ("Install the cycle, set the envelope, and measure what came out.");
            refreshActionRank();

            //  The sentence a user reads after a drop, before the preset exists:
            //  what the engine found, in the units it found it in.
            status_ = juce::String::fromUTF8 ("1 cycle at ")
                    + juce::String (match_.tablePitchHz, 1) + " Hz"
                    + juce::String::fromUTF8 ("  \xc2\xb7  ")
                    + juce::String ((int) match_.onsets.size()) + " onsets"
                    + juce::String::fromUTF8 ("  \xc2\xb7  attack ")
                    + juce::String (match_.attackSec * 1000.0, 1) + " ms";

            if (match_.trimmedSamples > 0)
                status_ << juce::String::fromUTF8 ("  \xc2\xb7  trimmed ")
                        << juce::String (juce::roundToInt (1000.0 * match_.trimmedSamples
                                                           / (double) ossm::kAnalysisRate))
                        << " ms of lead-in";

            repaint();

            if (autoBuild_ || quickMode_)
            {
                autoBuild_ = false;

                //  One turn later, so the readout is on screen before the render
                //  freezes it: a page that goes still with empty panels reads as
                //  a hang. force = true, because in quick mode the file just
                //  dropped is the whole intent and the CONFIRM REPRESS exists to
                //  protect a patch somebody built by hand.
                juce::Component::SafePointer<MatchPage> safe (this);
                juce::MessageManager::callAsync ([safe]
                {
                    if (auto* page = safe.getComponent())
                        page->buildPreset (true);
                });
            }
        }

        void buildWaveformPeaks()
        {
            srcLo_.assign ((size_t) kPeakCols, 0.0f);
            srcHi_.assign ((size_t) kPeakCols, 0.0f);

            const int n = (int) src_.mono.size();

            if (n <= 0)
                return;

            for (int c = 0; c < kPeakCols; ++c)
            {
                const int a = (int) ((juce::int64) c * n / kPeakCols);
                const int b = juce::jmax (a + 1, (int) ((juce::int64) (c + 1) * n / kPeakCols));

                float lo = 0.0f, hi = 0.0f;

                for (int i = a; i < b && i < n; ++i)
                {
                    lo = juce::jmin (lo, src_.mono[(size_t) i]);
                    hi = juce::jmax (hi, src_.mono[(size_t) i]);
                }

                srcLo_[(size_t) c] = lo;
                srcHi_[(size_t) c] = hi;
            }
        }

        // ====================================================================
        //  BUILD — the four numbers become a patch
        // ====================================================================
        //
        //  A build is destructive: it starts from Init, because the band
        //  comparison measures the whole chain and a filter or an effect left
        //  over from the previous preset would be measured as part of this one.
        //  So it asks - once, and only when there is something to lose. Two
        //  presses of the same button, not a modal: a modal window inside a
        //  plugin editor is the one thing that does not reliably work in every
        //  host.
        void buildInternal (bool force)
        {
            if (! analysed_ || filePath_.isEmpty())
                return;

            const juce::File file (filePath_);

            if (! file.existsAsFile())
            {
                status_ = "the source file is gone: " + file.getFileName();
                repaint (footR_); repaint (statusR_);
                return;
            }

            if (hasSomethingToLose() && ! armed_ && ! force)
            {
                armed_ = true;
                refreshBuildButtonText();
                startTimer (4000);
                status_ = "BUILD starts from Init and discards \"" + patchName_
                        + "\" - press CONFIRM REPLACE to go ahead";
                repaint (footR_); repaint (statusR_);
                return;
            }

            armed_ = false;
            stopTimer();
            refreshBuildButtonText();

            //  Reset only once everything the build needs is known to exist, so
            //  a failure cannot cost the user the patch they had. The creator is
            //  taken *after* init(), which is the order the old page used and
            //  the only order that stays right if init() ever starts swapping
            //  the creators instead of re-initialising them.
            proc_.engine().loadInitPreset();

            auto* creator = proc_.engine().getWavetableCreator (0);

            if (creator == nullptr || ! osmatch::installSingleFrameTable (*creator,
                                                                        match_.wavetable,
                                                                        file.getFileNameWithoutExtension()))
            {
                status_ = "the table came out empty";
                repaint (footR_); repaint (statusR_);
                return;
            }

            tableInstalled_ = true;
            readBackTable (*creator, file.getFileNameWithoutExtension());

            applyEnvelope();

            builtFrom_      = filePath_;
            builtPatchName_ = proc_.engine().getPresetName();
            patchName_      = builtPatchName_;

            rendered_ = false;
            save_.setEnabled (false);
            refreshActionRank();

            status_ = "built 1 cycle at " + juce::String (match_.tablePitchHz, 1)
                    + juce::String::fromUTF8 (" Hz  \xc2\xb7  measuring ...");
            repaint();

            measureRenderedBands();
        }

        /** What the engine actually holds, not what was handed to it. */
        void readBackTable (WavetableCreator& creator, const juce::String& name)
        {
            auto* table = creator.getWavetable();

            if (table == nullptr)
            {
                tableInstalled_ = false;
                return;
            }

            const int frames = table->numFrames();
            double sumSq = 0.0, peak = 0.0;
            const int size = vital::WaveFrame::kWaveformSize;

            for (int f = 0; f < frames; ++f)
            {
                const float* frame = table->getBuffer (f);

                for (int i = 0; i < size; ++i)
                {
                    sumSq += (double) frame[i] * (double) frame[i];
                    peak = juce::jmax (peak, (double) std::abs (frame[i]));
                }
            }

            const double n = (double) juce::jmax (1, frames * size);

            tablePeak_ = (float) peak;
            tableRms_  = (float) std::sqrt (sumSq / n);

            dumpTable (*table);

            juce::ignoreUnused (name);
        }

        /**
            ADSR, in the units the engine's controls are actually in.

            Three of these look like they should be seconds and are not.
            `env_1_attack` and `env_1_decay` are quarter-power inputs: the module
            graph inserts a `cr::Quart()` (x^4) between the control and the
            envelope (synth_module.cpp), so the engine's own maximum of 2.37842
            is 32 s and the number the envelope sees is value^4. Syntheon's
            converter writes `sqrt(sqrt(attack))` for exactly this reason, and it
            is the one place where copying upstream is not just faithful but
            necessary - writing `attack` directly would give a 0.0197 s attack
            where the model said 19.7 ms.

            The envelope's time is clamped to the model's own range before the
            root: 2 s is `max_attack_secs` in model.py, and anything beyond it
            (a NaN, an extrapolated head) would clamp silently inside
            setControlValue and leave a number nobody chose.
        */
        void applyEnvelope()
        {
            const auto quarterPower = [] (double seconds)
            {
                const double s = juce::jlimit (0.0, 2.0, seconds);
                return (float) std::pow (s, 0.25);
            };

            proc_.setControlValue ("env_1_attack",  quarterPower (match_.attackSec));
            proc_.setControlValue ("env_1_decay",   quarterPower (match_.decaySec));
            proc_.setControlValue ("env_1_sustain", (float) juce::jlimit (0.0, 1.0, match_.sustain));

            //  One wavetable, so the model's attention is 1.0 and the oscillator
            //  level is that number directly. Written rather than assumed so a
            //  future multi-table model cannot quietly land here at 0.5.
            proc_.setControlValue ("osc_1_on",    1.0f);
            proc_.setControlValue ("osc_1_level", juce::jlimit (0.0f, 1.0f, (float) match_.attention));
        }

        bool hasSomethingToLose() const
        {
            if (patchName_.isEmpty() && builtFrom_.isEmpty())
                return false;               // a fresh Init patch: nothing to lose

            //  Deliberately not "the same source file": a build is how a patch
            //  is made here, and trying a second recording is the same gesture
            //  as trying the first. What matters is whether the name the build
            //  left behind is still the name in the engine.
            const bool engineHoldsThisPagesWork = builtFrom_.isNotEmpty()
                                               && patchName_ == builtPatchName_;
            return ! engineHoldsThisPagesWork;
        }

        void refreshBuildButtonText()
        {
            build_.setButtonText (armed_ ? "CONFIRM REPLACE" : "BUILD PRESET");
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

        // ---- measurement ----------------------------------------------------
        void measureRenderedBands()
        {
            //  analyseLoadedPreset suspends processing and takes the processor's
            //  callback lock, which is what the `analyze` control command does -
            //  the same render, on the same footing, just asked for by a button.
            //
            //  The dump is asked for here rather than at SAVE because this is the
            //  render the band numbers come from: keeping it means the wav, the
            //  preset and the numbers in the sidecar are one render.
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
                repaint();
                return;
            }

            if (! doc.is_object() || ! doc.value ("ok", false) || doc.count ("bandsDb") == 0)
            {
                status_ = "measurement failed: "
                        + juce::String (doc.value ("error", std::string ("no bands")));
                repaint();
                return;
            }

            std::array<float, 8> bands { };

            for (size_t i = 0; i < bands.size() && i < doc["bandsDb"].size(); ++i)
                bands[i] = doc["bandsDb"][i].get<float>();

            bandRendered_ = bands;
            rendered_ = true;
            save_.setEnabled (true);
            refreshActionRank();

            //  Worst band, not the mean: an average lets one dead octave hide
            //  behind seven good ones - and named, because "49 dB off" with no
            //  band is a number a user cannot act on. Both sides are floored at
            //  -60 dB first: without it a band that is silent in both
            //  measurements reports the difference between two readings of
            //  nothing (measured: a near-perfect match once read 98 dB).
            float worst = 0.0f;
            int worstBand = 0;

            for (size_t i = 0; i < bands.size(); ++i)
            {
                const float rendered = juce::jmax (bands[i], -60.0f);
                const float target   = juce::jmax (bandTarget_[i], -60.0f);
                const float delta = std::abs (rendered - target);

                if (delta > worst)
                {
                    worst = delta;
                    worstBand = (int) i;
                }
            }

            worstBandDb_ = worst;
            worstBandIndex_ = worstBand;

            status_ = "built 1 cycle at " + juce::String (match_.tablePitchHz, 1)
                    + juce::String::fromUTF8 (" Hz  \xc2\xb7  worst band ") + juce::String (worst, 1) + " dB at B"
                    + juce::String (worstBand + 1);
            repaint();

            quickSaveIfEnabled();
        }

        //  The everyday path: a dropped wav is a finished preset, not a
        //  measurement. Saved under the recording's own name into Presets/Match
        //  - a folder of its own, because these are made in bulk and would
        //  otherwise bury a user's own patches.
        void quickSaveIfEnabled()
        {
            if (const char* saveTo = std::getenv ("ERRA_SYNTH_MATCH_SAVE");
                saveTo != nullptr && *saveTo != 0)
            {
                if (autoSaved_)
                    return;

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
                return;
            }

            if (! quickMode_ || autoSaved_)
                return;

            autoSaved_ = true;

            const juce::String stem = filePath_.isNotEmpty()
                                        ? juce::File (filePath_).getFileNameWithoutExtension()
                                        : juce::String ("sample");

            const juce::File dir = ErraSynthAudioProcessor::erraSynthPresetsDir()
                                      .getChildFile ("Match");
            const juce::File target = dir.getChildFile (stem + ".vital");

            juce::Component::SafePointer<MatchPage> safe (this);

            juce::MessageManager::callAsync ([safe, target, dir]
            {
                if (auto* page = safe.getComponent())
                {
                    dir.createDirectory();
                    page->writeBundle (target, true);
                }
            });
        }

        // ---- saving ---------------------------------------------------------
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
        //  callback because the quick path calls the same code.
        //
        //  loadAfter: the file just written becomes the sound the synth is
        //  making - without it the page would have saved a preset the engine is
        //  not playing.
        void writeBundle (const juce::File& file, bool loadAfter = false)
        {
            //  A .vital is written from `init.vital`, not from the live state -
            //  PresetWriter.h has the measurements behind that decision. The two
            //  other formats have no upstream document to follow, so they keep
            //  the writer they had.
            const bool asVital = ! file.hasFileExtension ("errasynth")
                              && ! file.hasFileExtension ("fxp");

            const juce::File target = asVital ? file.withFileExtension ("vital") : file;

            bool written = false;
            juce::String why;

            if (asVital)
            {
                ossm::PresetPatch patch;
                patch.wave      = match_.wavetable;
                patch.attackSec = match_.attackSec;
                patch.decaySec  = match_.decaySec;
                patch.sustain   = match_.sustain;
                patch.attention = match_.attention;

                written = ossm::writeMatchedVital (BinaryData::init_vital,
                                                   (size_t) BinaryData::init_vitalSize,
                                                   patch, target, why);
            }
            else
            {
                written = proc_.savePreset (target);

                if (! written)
                    why = proc_.lastImportMessage;
            }

            if (! written)
            {
                status_ = "could not save " + file.getFileName()
                        + (why.isEmpty() ? juce::String() : " - " + why);
                repaint (footR_); repaint (statusR_);
                return;
            }

            const juce::File wavOut  = target.withFileExtension ("wav");
            const juce::File jsonOut = target.withFileExtension ("match.json");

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
            ex["preset"]   = target.getFullPathName().toStdString();
            ex["json"]     = jsonOut.getFullPathName().toStdString();
            ex["source"]   = filePath_.toStdString();
            ex["saved"]    = true;
            ex["wav_kept"] = haveWav;

            //  The engine side of the sidecar: what the model decided, so the
            //  report can be read without re-running inference.
            ex["engine"] = describe();
            doc["export"] = ex;

            jsonOut.replaceWithText (juce::String (doc.dump (2)));

            status_ = haveWav
                ? "saved " + target.getFileName() + " + .wav + .match.json"
                : "saved " + target.getFileName() + " - no wav, press BUILD again";

            //  One of the three formats cannot carry the table. A .vital now
            //  carries a float32 `wave_data` frame (PresetWriter.h) and an
            //  .errasynth carries the creator's own state. A .fxp is Serum 1's
            //  format and keeps a wavetable *name*, so it always lands on the
            //  other machine as a missing table. Saying that in the reply is
            //  cheaper than the bug report it prevents.
            const bool tableTravels = ! target.hasFileExtension ("fxp");
            if (! tableTravels)
                status_ += juce::String::fromUTF8 ("  \xc2\xb7  a .fxp names its table, it does not carry it");

            //  Reload through the same path the preset browser uses, so what is
            //  playing afterwards is the file on disk and not a second copy of
            //  the state that happens to still be in memory.
            if (loadAfter)
            {
                if (proc_.importPreset (target))
                    status_ = "converted " + juce::String (juce::roundToInt (src_.durationSeconds * 1000.0))
                            + juce::String::fromUTF8 (" ms  \xe2\x86\x92  \"") + target.getFileNameWithoutExtension()
                            + juce::String::fromUTF8 ("\"  \xc2\xb7  saved in ") + target.getParentDirectory().getFileName()
                            + juce::String::fromUTF8 ("  \xc2\xb7  now playing");
                else
                    status_ += juce::String::fromUTF8 ("  \xc2\xb7  but the synth could not load it back: ")
                             + proc_.lastImportMessage;
            }

            repaint (footR_); repaint (statusR_);
        }

        //  ERRA_SYNTH_MATCH_DUMP=<wav path>: write the frame the engine will
        //  actually read, plus the harmonic amplitudes it derives from it.
        //
        //  "The table is wrong" and "the playback is wrong" produce the same band
        //  numbers and are not the same bug. Env-guarded, like the other
        //  debugging channels: nothing in the product reads the file back.
        void dumpTable (vital::Wavetable& table)
        {
            const char* path = std::getenv ("ERRA_SYNTH_MATCH_DUMP");
            if (path == nullptr || *path == 0)
                return;

            const int frames = table.numFrames();
            const int size   = vital::WaveFrame::kWaveformSize;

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
                //  whole app down on the next write (0xC0000005).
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

        // ---- the note --------------------------------------------------------
        //  The note the patch is measured at. A frame is one cycle, so a frame
        //  cannot hold a component below its own fundamental: playing at the
        //  pitch the cycle was cut at is what makes the table reproduce the
        //  recording instead of transposing it.
        int midiNote() const
        {
            const double f = match_.tablePitchHz;

            if (f <= 0.0)
                return 60;

            return juce::jlimit (12, 108,
                                 (int) std::lround (69.0 + 12.0 * std::log2 (f / 440.0)));
        }

        // ====================================================================
        //  layout
        // ====================================================================
        void resized() override
        {
            auto r = getLocalBounds().reduced (kEdge);

            //  The right column is a card of actions on top and a card of
            //  numbers under it, measured from the top: what just happened and
            //  what to do next is the first thing read after a drop, while
            //  SUSTAIN and ONSETS are the footnote.
            const int actionsH = juce::jlimit (kActionsMin, kActionsH,
                                               (int) (getHeight() * 0.34f));

            footR_ = r.removeFromBottom (kFootH);
            r.removeFromBottom (2);

            bandsR_ = r.removeFromBottom (juce::jlimit (kBandMinH, kBandMaxH,
                                                        (int) (getHeight() * 0.20f)));
            r.removeFromBottom (kGap);

            auto right = r.removeFromRight (kRightW);
            r.removeFromRight (kGap);

            actionsR_ = right.removeFromTop (actionsH);
            right.removeFromTop (kGap);
            readoutR_ = right;

            //  The waveform takes the wider half: a source is read by shape,
            //  while the cycle is read by detail, and detail survives being
            //  narrow.
            sourceR_ = r.removeFromLeft ((int) (r.getWidth() * 0.46f));
            r.removeFromLeft (kGap);
            tableR_ = r;

            {
                auto a = actionsR_.reduced (10, 8);
                a.removeFromTop (kHeaderH + 4);

                const int statusH = juce::jmax (0, a.getHeight()
                                                     - (kPrimaryH + kSecondaryH + kTertiaryH + 3 * 6));

                statusR_ = a.removeFromTop (statusH);
                a.removeFromTop (6);
                drop_ .setBounds (a.removeFromTop (kPrimaryH));   a.removeFromTop (6);
                save_ .setBounds (a.removeFromTop (kSecondaryH)); a.removeFromTop (6);
                build_.setBounds (a.removeFromTop (kTertiaryH));
            }
        }

        // ====================================================================
        //  paint
        // ====================================================================
        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);

            //  Three colours on the page root, one per real surface, so a skin
            //  designer can reach them and a click anywhere lands on the thing
            //  that is actually there: the cards, the plots, the readout strips.
            ostheme::skinColour (*this, juce::ResizableWindow::backgroundColourId, kCardBg);
            ostheme::skinColour (*this, juce::Slider::backgroundColourId,          kPlotBg);
            ostheme::skinColour (*this, juce::TextEditor::backgroundColourId,      kFieldBg);

            g.fillAll (kPageBg);

            juce::Rectangle<int> inner;

            paintCard (g, sourceR_, "SOURCE", inner);
            paintWave (g, inner);

            juce::String tableTitle ("TABLE");

            if (! match_.wavetable.empty())
                tableTitle = juce::String::fromUTF8 ("TABLE  \xc2\xb7  1 CYCLE  \xc2\xb7  ")
                           + juce::String ((int) match_.wavetable.size()) + " PTS";

            paintCard (g, tableR_, tableTitle, inner);
            paintTable (g, inner);

            paintCard (g, actionsR_, "CONVERT", inner);
            paintStatus (g, statusR_);

            paintCard (g, readoutR_, "READOUT", inner);
            paintReadout (g, inner);

            juce::String bandsTitle;

            if (rendered_)
                bandsTitle = juce::String::fromUTF8 ("BANDS  \xc2\xb7  TARGET vs RENDERED  \xc2\xb7  WORST ");
            else
                bandsTitle = juce::String::fromUTF8 ("BANDS  \xc2\xb7  8-BAND LOG");

            if (rendered_)
                bandsTitle << juce::String (worstBandDb_, 1) << " dB @ B"
                           << juce::String (worstBandIndex_ + 1);

            //  Say it out loud when there was something to leave out. The
            //  measurement runs with the user module rack bypassed: that is the
            //  only way the numbers describe the synth instead of the user's FX,
            //  but it also means the bands on this page are not the bands a user
            //  hears playing the same patch.
            if (const auto* chain = proc_.getUserModuleChain())
                if (const int modules = chain->activeModuleCount(); modules > 0)
                    bandsTitle << juce::String::fromUTF8 ("  \xc2\xb7  ")
                               << juce::String (modules) << " USER MODULE"
                               << (modules == 1 ? "" : "S") << " BYPASSED";

            paintCard (g, bandsR_, bandsTitle, inner);
            paintBands (g, inner);

            paintFoot (g, footR_);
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

            if (srcLo_.empty())
            {
                //  A drop target has to look like one before the pointer is over
                //  it. A dashed outline says "something goes here" without a
                //  word, and the two lines under it are the whole of this
                //  feature's instructions.
                auto box = rf.reduced (10.0f);

                juce::Path outline;
                outline.addRoundedRectangle (box, 6.0f);

                juce::Path dashed;
                const float dashes[] { 5.0f, 4.0f };
                juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);

                g.setColour (kAccentOsc.base.withAlpha (dragHot_ ? 0.85f : 0.30f));
                g.fillPath (dashed);

                //  Three lines, centred as one block, rather than hung off the
                //  box edges - which read as unrelated captions in a tall box.
                //
                //  "DROP A WAV" was the whole instruction, and it says "any
                //  audio file". The first thing anyone tries is a drum hit -
                //  measured: LO-FI Kick (92).wav, 147 ms, pitch sweeping a
                //  fifth in 50 ms - and this path cannot cut a cycle from
                //  that. Naming the material is cheaper than naming the error.
                g.setFont (labelFont (metrics::kFontEmphasis));
                g.setColour (kOffText.withAlpha (dragHot_ ? 0.98f : 0.55f));
                g.drawText (dragHot_ ? "DROP IT" : "DROP A PITCHED NOTE",
                            box.withSizeKeepingCentre (box.getWidth(), 28.0f)
                               .translated (0.0f, -30.0f),
                            juce::Justification::centred, false);

                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (kOffText.withAlpha (dragHot_ ? 0.78f : 0.38f));
                g.drawText ("or press OPEN WAV",
                            box.withSizeKeepingCentre (box.getWidth(), 18.0f)
                               .translated (0.0f, -2.0f),
                            juce::Justification::centred, false);

                g.setColour (kOffText.withAlpha (dragHot_ ? 0.62f : 0.30f));
                g.drawText ("bass / lead / keys / voice - not a drum hit",
                            box.withSizeKeepingCentre (box.getWidth(), 18.0f)
                               .translated (0.0f, 16.0f),
                            juce::Justification::centred, false);
                return;
            }

            //  The zero line only exists once there is a waveform to sit
            //  against; across an empty plot it reads as a divider.
            g.setColour (kBorder.withAlpha (0.45f));
            g.fillRect (juce::Rectangle<float> (rf.getX(), mid, rf.getWidth(), 1.0f));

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

            //  The numbers the drop itself can be trusted to produce. Pitch,
            //  envelope and onsets are *not* here - they are the engine's, and
            //  they live in the readout.
            g.setFont (valueFont (metrics::kFontCaption));
            g.setColour (kBodyText.withAlpha (0.72f));
            g.drawText (juce::String (src_.peakDb, 1) + juce::String::fromUTF8 (" dBFS   \xc2\xb7   rms ")
                          + juce::String (src_.rmsDb, 1)
                          + juce::String::fromUTF8 ("   \xc2\xb7   crest ") + juce::String (src_.crestDb, 1),
                        area.reduced (8, 6), juce::Justification::topLeft, false);

            g.setColour (kOffText.withAlpha (0.7f));
            g.drawText (fileName_, area.reduced (8, 6), juce::Justification::bottomLeft, true);
        }

        //  The cycle, at its own scale. One period of 2048 points across the
        //  card, drawn as a filled band between the sample and the zero line so
        //  the shape is legible at any width - a 2048-point polyline in a 400 px
        //  card loses two thirds of its points and reads as noise.
        void paintTable (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            const auto rf = area.toFloat();
            g.setColour (kPlotBg);
            g.fillRoundedRectangle (rf, 4.0f);

            const float mid = rf.getCentreY();

            if (match_.wavetable.empty())
            {
                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (kOffText.withAlpha (0.35f));
                g.drawText ("no cycle cut yet", area.reduced (10, 8),
                            juce::Justification::centred, false);
                return;
            }

            g.setColour (kBorder.withAlpha (0.45f));
            g.fillRect (juce::Rectangle<float> (rf.getX(), mid, rf.getWidth(), 1.0f));

            const int n = (int) match_.wavetable.size();
            const int w = juce::jmax (1, area.getWidth() - 2);
            const float half = rf.getHeight() * 0.44f;
            const float x0 = rf.getX() + 1.0f;

            //  One vertical bar per pixel column, spanning that column's
            //  min..max of the table. Exactly the peak view the waveform uses,
            //  so the two pictures are read the same way.
            g.setColour (kAccentEngine.base.withAlpha (0.9f));

            juce::Path p;
            for (int x = 0; x < w; ++x)
            {
                const int c0 = (int) ((juce::int64) x * n / w);
                const int c1 = juce::jmax (c0 + 1, (int) ((juce::int64) (x + 1) * n / w));

                float lo = 0.0f, hi = 0.0f;
                for (int c = c0; c < c1 && c < n; ++c)
                {
                    lo = juce::jmin (lo, match_.wavetable[(size_t) c]);
                    hi = juce::jmax (hi, match_.wavetable[(size_t) c]);
                }

                p.addRectangle (x0 + (float) x, mid - hi * half,
                                1.0f, juce::jmax (1.0f, (hi - lo) * half));
            }
            g.fillPath (p);

            //  The two numbers that say whether the cut was sane: the pitch it
            //  was taken at and the period that pitch implies. A table cut at
            //  twice the real pitch sounds an octave high and looks exactly like
            //  this one otherwise.
            g.setFont (valueFont (metrics::kFontCaption));
            g.setColour (kBodyText.withAlpha (0.72f));
            g.drawText (juce::String (match_.tablePitchHz, 1) + juce::String::fromUTF8 (" Hz   \xc2\xb7   ")
                          + juce::String (match_.periodSamples) + " smp/cycle",
                        area.reduced (8, 6), juce::Justification::topLeft, false);

            g.setColour (kOffText.withAlpha (0.7f));
            g.drawText ("peak " + juce::String (tableInstalled_ ? tablePeak_ : 0.0f, 3)
                          + juce::String::fromUTF8 ("   \xc2\xb7   rms ")
                          + juce::String (tableInstalled_ ? tableRms_ : 0.0f, 3),
                        area.reduced (8, 6), juce::Justification::bottomRight, false);
        }

        void paintReadout (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            struct Row { const char* label; juce::String value; };

            const auto ms = [] (double seconds)
            {
                return juce::String (seconds * 1000.0, seconds < 0.1 ? 2 : 1) + " ms";
            };

            //  Sustain is a level, and the model's level for anything with an
            //  attack is around 4e-4 - three decimals printed "0.000" for every
            //  material with a decay, which reads as "the head returned nothing".
            //  Four significant digits keep the number that is actually there
            //  without pretending to a precision it does not have.
            const auto sustainText = [] (double level)
            {
                if (level <= 0.0)
                    return juce::String ("0");

                if (level >= 0.01)
                    return juce::String (level, 3);

                return juce::String (level, juce::jlimit (3, 7,
                                                         3 - (int) std::floor (std::log10 (level))));
            };

            const std::array<Row, 6> rows {{
                { "PITCH",   analysed_ ? juce::String (match_.tablePitchHz, 1) + " Hz" : juce::String ("--") },
                { "PERIOD",  analysed_ ? juce::String (match_.periodSamples) + " smp"  : juce::String ("--") },
                { "ATTACK",  analysed_ ? ms (match_.attackSec)                        : juce::String ("--") },
                { "DECAY",   analysed_ ? ms (match_.decaySec)                         : juce::String ("--") },
                { "SUSTAIN", analysed_ ? sustainText (match_.sustain)                 : juce::String ("--") },
                { "ONSETS",  analysed_ ? juce::String ((int) match_.onsets.size())    : juce::String ("--") },
            }};

            auto r = area;
            const int rowH = 22;

            for (const auto& row : rows)
            {
                auto line = r.removeFromTop (rowH);

                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (kOffText.withAlpha (0.7f));
                g.drawText (row.label, line, juce::Justification::centredLeft, false);

                g.setFont (valueFont (metrics::kFontTitle));
                g.setColour (kBodyText.withAlpha (row.value == "--" ? 0.4f : 0.92f));
                g.drawText (row.value, line, juce::Justification::centredRight, false);
            }

            //  The verdict, at the foot of the readout: which engine ran, over
            //  how much audio, and whether anything had to be trimmed to make it
            //  run at all. A tag, not a button - it is the sentence that explains
            //  the numbers rather than a control.
            auto pill = r.removeFromBottom (26).reduced (0, 3);
            if (pill.getHeight() <= 0)
                return;

            const auto tint = analysed_ ? kAccentEngine.base
                                        : (match_.error.empty() ? kOffText : kDanger);

            g.setColour (tint.withAlpha (analysed_ ? 0.85f : 0.28f));
            g.fillRoundedRectangle (pill.removeFromLeft (3).reduced (0, 2).toFloat(), 1.5f);

            pill.removeFromLeft (7);
            g.setFont (labelFont (metrics::kFontCaption));
            g.setColour (tint.withAlpha (analysed_ ? 0.95f : 0.45f));
            g.drawText (engineLine(), pill, juce::Justification::centredLeft, false);
        }

        juce::String engineLine() const
        {
            //  juce::String (const char*) decodes through CharPointer_ASCII, i.e.
            //  Latin-1, so a middle dot written either as \xc2\xb7 or as raw UTF-8
            //  bytes renders as "Â·". Every separator in this file goes through
            //  fromUTF8 for that reason - it is not decoration.
            if (! match_.error.empty())
                return juce::String::fromUTF8 ("SYNTHEON  \xc2\xb7  NO WAVETABLE");

            if (! analysed_)
                return juce::String::fromUTF8 ("SYNTHEON  \xc2\xb7  WAITING");

            auto s = juce::String::fromUTF8 ("SYNTHEON  \xc2\xb7  ");

            s << juce::String (match_.sampleCount / (double) ossm::kAnalysisRate, 2) << " s @ "
              << juce::String ((int) ossm::kAnalysisRate / 1000) << " kHz";

            if (match_.trimmedSamples > 0)
                s << juce::String::fromUTF8 ("  \xc2\xb7  TRIMMED ")
                  << juce::String (juce::roundToInt (1000.0 * match_.trimmedSamples
                                                     / (double) ossm::kAnalysisRate))
                  << " ms";

            return s;
        }

        //  One rail. `filled` is the render and the outline is the target, and
        //  the two are drawn differently on purpose: eight pairs of filled bars
        //  in two blues say "two things happened here", while a line over a bar
        //  says "this is the level you were aiming at" - which is the question
        //  the card exists to answer, with no legend needed to ask it.
        static void drawRail (juce::Graphics& g, juce::Rectangle<float> r, float db,
                              juce::Colour c, bool filled)
        {
            if (r.getWidth() < 1.0f || r.getHeight() < 1.0f)
                return;

            g.setColour (kBorder.withAlpha (0.3f));
            g.fillRoundedRectangle (r, 2.0f);

            const float t = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            if (t <= 0.001f)
                return;

            const float h = r.getHeight() * t;
            const auto  body = r.withHeight (h).withY (r.getBottom() - h);

            if (filled)
            {
                g.setColour (c);
                g.fillRoundedRectangle (body, 2.0f);
                return;
            }

            //  The target: its own level as a line, plus the faintest body so a
            //  band that is close to silent still shows where the line is.
            g.setColour (c.withAlpha (0.16f));
            g.fillRoundedRectangle (body, 2.0f);
            g.setColour (c);
            g.fillRect (juce::Rectangle<float> (r.getX(), body.getY() - 1.0f, r.getWidth(), 2.0f));
        }

        void paintBands (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            const auto rf = area.toFloat();
            g.setColour (kPlotBg);
            g.fillRoundedRectangle (rf, 4.0f);

            //  Before anything is measured, eight columns of two empty rails is
            //  sixteen identical grey blocks - which reads as a chart that is
            //  broken rather than one that is waiting. Say which it is.
            if (! analysed_)
            {
                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (kOffText.withAlpha (0.4f));
                g.drawText ("drop a file to compare its eight bands",
                            area, juce::Justification::centred, false);
                return;
            }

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

                drawRail (g, left,  bandTarget_[i],   kAccentEngine.base.withAlpha (0.75f), false);
                drawRail (g, right, bandRendered_[i], kAccentOsc.base.withAlpha (0.9f),    true);

                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (kOffText.withAlpha (rendered_
                                                   ? (i == worstBandIndex_ ? 0.95f : 0.6f)
                                                   : 0.6f));
                g.drawText ("B" + juce::String (i + 1),
                            juce::Rectangle<float> (x, rf.getBottom() - 17.0f, colW, 14.0f).toNearestInt(),
                            juce::Justification::centred, false);
            }
        }

        // ---- the CONVERT card's status sentence ------------------------------
        //  What just happened, in one sentence, in the card where the action is.
        //  Every message this page writes lives here rather than in a strip
        //  along the bottom edge, because "converted 2000 ms of audio -> pluck16,
        //  saved and now playing" is not a log line, it is the product.
        enum class Mood { idle, busy, ok, warn, bad };

        //  Derived from the message rather than set beside each of the writes: a
        //  mood that has to be remembered at every call site is a mood that is
        //  wrong at the next one. Anything that matches none of the prefixes
        //  reads as ordinary information, which is the safe default.
        static Mood moodOf (const juce::String& s)
        {
            if (s.isEmpty())
                return Mood::idle;

            const auto l = s.toLowerCase();

            if (l.startsWith ("reading") || l.startsWith ("measuring") || l.startsWith ("building")
                || l.startsWith ("converting"))
                return Mood::busy;

            if (l.startsWith ("converted") || l.startsWith ("saved") || l.startsWith ("built")
                || l.startsWith ("loaded as") || l.startsWith ("1 cycle"))
                return Mood::ok;

            for (const char* phrase : { "cannot", "could not", "no wavetable", "came out empty",
                                        "failed", "is gone", "refused", "not readable",
                                        "no pitch" })
                if (l.contains (phrase))
                    return Mood::bad;

            return Mood::idle;
        }

        juce::Colour moodColour() const
        {
            //  armed_ outranks the message: the button under this sentence now
            //  says CONFIRM REPLACE, so the sentence has to look like a question
            //  rather than a result.
            if (armed_)
                return kMinor;

            switch (moodOf (status_))
            {
                case Mood::busy: return kMinor;
                case Mood::ok:   return kAccentOsc.base;
                case Mood::bad:  return kDanger;
                case Mood::warn: return kMinor;
                case Mood::idle: break;
            }

            return kOffText;
        }

        void paintStatus (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            const auto ink  = moodColour();
            const bool idle = moodOf (status_) == Mood::idle;

            auto r = area;

            //  The dot belongs to the first line, not to the middle of the
            //  block: this sentence is three lines when it is long, and a dot
            //  floating at the vertical centre of a paragraph points at nothing.
            g.setColour (ink.withAlpha (idle ? 0.45f : 0.95f));
            g.fillEllipse (juce::Rectangle<float> (r.getX() + 1.0f, r.getY() + 5.0f, 5.0f, 5.0f));

            r.removeFromLeft (14);

            g.setFont (labelFont (metrics::kFontEmphasis));
            g.setColour ((idle ? kOffText : kBodyText).withAlpha (idle ? 0.72f : 0.96f));

            //  The idle text is the whole instruction for the whole feature, so
            //  it is written out rather than left to the button label.
            g.drawFittedText (status_.isNotEmpty()
                                ? status_
                                : juce::String ("Drop a pitched wav anywhere on this page - it "
                                                "becomes a preset and starts playing."),
                              r, juce::Justification::topLeft, 5, 1.0f);
        }

        void paintFoot (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            g.setFont (valueFont (metrics::kFontCaption));
            g.setColour (kOffText.withAlpha (0.55f));

            //  fromUTF8, not juce::String(const char*): that constructor takes
            //  ASCII and turns the middle dot into "Â·".
            juce::String left = fileName_.isNotEmpty() ? fileName_ : juce::String ("no source");
            left << juce::String::fromUTF8 ("  \xc2\xb7  ")
                 << (tableInstalled_ ? juce::String ("1-frame table")
                                     : juce::String ("no table"));

            g.drawText (left, area, juce::Justification::centredLeft, true);

            g.drawText (patchName_.isEmpty() ? juce::String ("init patch") : patchName_,
                        area, juce::Justification::centredRight, true);
        }

        // ---- skin ------------------------------------------------------------
        void refreshSkinColours() override { repaint(); }

        // ---- file drop -------------------------------------------------------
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

        juce::AudioFormatManager formats_;
    };
}
