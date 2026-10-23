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
#include "../MatchGrow.h"          // the search behind the GROW tree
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
//  in a list shows none of that, so this page puts the evidence on screen:
//
//      SOURCE   what did I give it          — the waveform, and its numbers
//      CONVERT  what happened, and what now — one sentence, three ranked buttons
//      TABLE    what did it make of it      — the frames, cut from the periods
//      BANDS    how close did it get        — 8 log bands, target vs rendered
//      GROW     is there anything closer    — the candidate tree, folded to a bar
//
//  The two halves are at different ranks, and that is the layout's whole point.
//  The everyday path is one gesture: drop a file and by the time the user looks
//  back there is a preset named after it, saved in Presets/Match and playing -
//  so CONVERT is at the top of the column with the sentence that says so, and
//  the tree is a single folded bar until it is asked for. It used to open at
//  30% of the page with "press GROW" written in the middle of it, while the
//  sentence explaining the conversion was one 10px line at the very bottom:
//  the page was shaped like its author's bench rather than its user's task.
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

            //  One action per rank, and only one of them is filled.
            //
            //  The page's promise is "drop a wav, get a patch", and OPEN WAV is
            //  the only control that starts it - so it is the only control with
            //  the accent behind it. The other two are a copy-out and a re-run;
            //  three buttons of equal weight is a page with no primary action,
            //  which is what this card was before. Heights say the same thing
            //  again in resized(), so the hierarchy survives a skin that has no
            //  accent colour worth filling with.
            ostheme::skinColour (drop_,  juce::TextButton::buttonColourId,    kAccentOsc.base, 0.90f);
            ostheme::skinColour (drop_,  juce::TextButton::textColourOffId,   kHeadingText);
            ostheme::skinColour (save_,  juce::TextButton::buttonColourId,    kFieldBg);
            ostheme::skinColour (save_,  juce::TextButton::textColourOffId,   kBodyText);
            ostheme::skinColour (build_, juce::TextButton::buttonColourId,    kPlotBg);
            ostheme::skinColour (build_, juce::TextButton::textColourOffId,   kOffText);

            drop_.onClick = [this] { chooseFile(); };
            build_.onClick = [this] { buildPreset (false); };
            save_ .onClick = [this] { savePreset(); };
            growBtn_.onClick = [this] { growState_ == GrowState::running ? cancelGrow() : startGrow(); };

            growBtn_.setTooltip ("Searches four strands of candidates around the built patch, "
                                 "each node a whole preset. Click a node to hear it.");
            growBtn_.setEnabled (false);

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

            for (auto* b : { &drop_, &build_, &save_, &growBtn_ })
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

            //  ERRA_SYNTH_MATCH_QUICK=0 turns the drop-to-preset behaviour off.
            //
            //  On by default because that IS the feature: drop a wav, and 0.3 s
            //  later the synth is playing it and it is saved under its own name.
            //  Off is for the other job this page also does - watching eight
            //  bands and growing a tree - where an automatic save would write a
            //  file every time a candidate was tried.
            if (const char* quick = std::getenv ("ERRA_SYNTH_MATCH_QUICK"))
            {
                const juce::String q = juce::String::fromUTF8 (quick).trim().toLowerCase();
                quickMode_ = ! (q == "0" || q.startsWith ("off") || q.startsWith ("no")
                                || q.startsWith ("false"));
            }

            //  ERRA_SYNTH_MATCH_GROW=1 presses GROW as soon as BUILD's bands land.
            //
            //  Same footing again: a tree takes half a minute to grow and it is
            //  the one thing on this page that cannot be photographed by clicking
            //  twice, because the click has to happen before the screenshot and
            //  the screenshot has to wait for the last node.
            if (std::getenv ("ERRA_SYNTH_MATCH_GROW") != nullptr)
            {
                autoGrow_ = true;
                //  A run that presses GROW itself has to be able to see the
                //  tree it grew: the collapsed bar would hide the very thing
                //  the run exists to photograph.
                growOpen_ = true;
            }

            //  ERRA_SYNTH_MATCH_GROW_SOURCE=shapes grows that tree against the
            //  engine's own wave shapes instead of against the recording;
            //  `synth` keeps that table and swaps the genome for the
            //  synthesizer's own. Same footing as the three above: one variable,
            //  no state that survives a launch, so a comparison run differs from
            //  its control in exactly the thing being compared.
            //
            //  `growSourceGiven` is kept because the table plan below moves the
            //  source to make itself effective, and a run that named its branch
            //  must keep it - see the TABLE block.
            bool growSourceGiven = false;

            if (const char* growSource = std::getenv ("ERRA_SYNTH_MATCH_GROW_SOURCE"))
            {
                growSource_ = sourceFromName (growSource);
                growSourceGiven = true;
            }

            //  ERRA_SYNTH_MATCH_ALIGN=<frames> lets a candidate slide in time
            //  before it is graded; 0 (or absent) is the strict ruler. Same
            //  footing again, and it has to be, because the whole point of the
            //  comparison is one difference at a time.
            if (const char* align = std::getenv ("ERRA_SYNTH_MATCH_ALIGN"))
                growAlign_ = juce::jlimit (0, 25, juce::String (align).getIntValue());

            //  ERRA_SYNTH_MATCH_TRIM=1 compares from the recording's first
            //  audible frame instead of from frame zero.
            if (const char* trim = std::getenv ("ERRA_SYNTH_MATCH_TRIM"))
                growTrimLead_ = juce::String (trim) == "1";

            //  ERRA_SYNTH_MATCH_LFO=0 drops the four LFO genes from the synth
            //  genome - the control for "did the LFO help, or did four more
            //  dimensions just move the box".
            if (const char* lfo = std::getenv ("ERRA_SYNTH_MATCH_LFO"))
                growLfo_ = juce::String (lfo) != "0";

            //  ERRA_SYNTH_MATCH_BOX=<n> changes how many points fill the box.
            if (const char* box = std::getenv ("ERRA_SYNTH_MATCH_BOX"))
                growBox_ = juce::jlimit (16, 512, juce::String (box).getIntValue());

            //  ERRA_SYNTH_MATCH_STARTS=<k> descends from the k best points of
            //  the box and keeps the best ending.
            if (const char* starts = std::getenv ("ERRA_SYNTH_MATCH_STARTS"))
                growStarts_ = juce::jlimit (1, 8, juce::String (starts).getIntValue());

            //  ERRA_SYNTH_MATCH_TOL=<dB> is how much better a step has to be
            //  before descent takes it. 0 restores the old every-improvement
            //  behaviour, which is what every number before 18.12 was measured
            //  with; the default is the drift floor found in 18.12.
            if (const char* tol = std::getenv ("ERRA_SYNTH_MATCH_TOL"))
                growTolerance_ = juce::jlimit (0.0f, 1.0f,
                                               (float) juce::String (tol).getDoubleValue());

            //  ERRA_SYNTH_MATCH_BOXSEQ=kronecker|halton picks how the box is
            //  filled. Kronecker is the default: a rotation of frac (sqrt (p))
            //  instead of Halton's digit reversal. Both are low-discrepancy,
            //  but Halton stops being so once the genome is deep - with 300
            //  points over 25 axes its 2-D projections correlate at |r| = 0.65,
            //  which was the 2.9 dB basin lottery of docs 18.12 (18.13).
            if (const char* seq = std::getenv ("ERRA_SYNTH_MATCH_BOXSEQ"))
            {
                const auto name = juce::String (seq).trim().toLowerCase();

                if (name.startsWith ("halton"))
                    growKronecker_ = false;
                else if (name.startsWith ("kron"))
                    growKronecker_ = true;
            }

            //  ERRA_SYNTH_MATCH_TABLE=shapes|sample|splice names the same plan
            //  the TABLE card's strip offers, so a headless run and a hand on
            //  the strip land on identical state.
            //
            //  `shapes` is the historical behaviour and stays the default: six
            //  static single-cycle waves, blended along the frame axis. It is
            //  also what every number before 18.16 was measured on.
            //
            //  `sample` - the REC chip - builds the table out of the
            //  recording's own cycles (installSampleTable, one cycle per
            //  frame). The reason to want it: the worst band of every
            //  shapes-grown tree landed at B6/B7 (2137-10492 Hz) at 12-24 dB -
            //  the tree with the best mean of all still carried 12.35 dB there
            //  - and six harmonic textbook waves have nothing in that region to
            //  match a plucked string's attack noise against. The hole is in
            //  the palette, not in the search.
            //
            //  `splice` - the SPLICE chip - builds it out of consecutive
            //  2048-sample windows with no pitch detection. That is the only
            //  one of the three that can carry material which is not pitched at
            //  all - a granular texture, a comb-filtered buzz, a noise pad.
            //  Asking `sample` to describe those is asking for a period that
            //  does not exist; detectPitch returns a number anyway, and the
            //  table ends up a slice of noise.
            //
            //  The variable names a plan rather than only a mode, so it also
            //  moves growSource_ - before this, TABLE=sample with the default
            //  source left the mode inert, because startGrow skips the table
            //  swap entirely on the sample branch. A switch that is set and
            //  does nothing is worse than no switch.
            //
            //  Except when GROW_SOURCE was given: that is a run that said which
            //  branch it wants, and it keeps it. `GROW_SOURCE=synth
            //  TABLE=splice` is the documented pair (synth genome, spliced
            //  table) and this must not quietly turn it into a shapes run.
            if (const char* table = std::getenv ("ERRA_SYNTH_MATCH_TABLE"))
            {
                if (const int plan = tablePlanFromName (juce::String (table)); plan >= 0)
                {
                    if (plan == 0)
                        growTableMode_ = 0;
                    else if (plan != 4)
                        growTableMode_ = plan - 1;

                    if (! growSourceGiven)
                    {
                        growSource_ = plan == 0 ? GrowSource::sample
                                    : plan == 4 ? GrowSource::synth
                                                : GrowSource::shapes;
                    }

                    const double hz = previewNoteHz();

                    if (analysed_ && hz > 0.0)
                        status_ = juce::String ("grow from ") + juce::String (tablePlanName (plan)).toLowerCase()
                                + juce::String::fromUTF8 ("  \xc2\xb7  note ")
                                + juce::String (juce::roundToInt (hz)) + " Hz";
                }
            }

            //  ERRA_SYNTH_MATCH_NOTE=<Hz> pins the playback note of a recording
            //  table. Only useful for measuring the note heuristic; 0 (or unset)
            //  leaves it to tablePlayF0().
            if (const char* note = std::getenv ("ERRA_SYNTH_MATCH_NOTE"))
                forcedTableF0_ = juce::jlimit (20.0, 4000.0, juce::String (note).getDoubleValue());

            //  ERRA_SYNTH_MATCH_GENES=CUTOFF,RES,DECAY,SUS keeps only those
            //  genes and drops the rest from the genome.
            //
            //  This is the counter-experiment to adding dimensions. A one-step
            //  probe on a settled tree said only five of the twenty-six could be
            //  heard at all (docs 18.10.5), and if that is true then the other
            //  twenty-one are not "extra reach", they are directions the Halton
            //  box has to spread its points across in order to reach the five
            //  that matter. Same box, same starts, same seed, fewer axes: if the
            //  short genome ties or wins, the long one was diluting itself.
            if (const char* only = std::getenv ("ERRA_SYNTH_MATCH_GENES"))
            {
                growGeneFilter_ = juce::StringArray::fromTokens (juce::String (only), ",", "");

                for (auto& token : growGeneFilter_)
                    token = token.trim();
            }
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
            repaint (footR_); repaint (statusR_);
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
            growBtn_.setEnabled (true);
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

            //  QUICK: a dropped wav is a finished preset, not a measurement.
            //
            //  This is the whole point of the page for the everyday case: drop a
            //  file, and by the time you look back the patch is already saved
            //  under the recording's own name and is playing. No chooser, no
            //  second press - the two things that made "load a wav" into a
            //  three-click procedure on a feature that measures 0.3 s end to end.
            //
            //  It is only skipped when ERRA_SYNTH_MATCH_SAVE names a path, so a
            //  verification run still writes exactly where it asked and cannot
            //  also land in the user's library. ERRA_SYNTH_MATCH_QUICK=0 turns
            //  the behaviour off outright for anyone who wants the old
            //  press-every-button page.
            if (quickMode_ && std::getenv ("ERRA_SYNTH_MATCH_SAVE") == nullptr && ! autoSaved_)
            {
                autoSaved_ = true;

                const juce::String stem = filePath_.isNotEmpty()
                                            ? juce::File (filePath_).getFileNameWithoutExtension()
                                            : juce::String ("sample");

                //  A folder of its own, not the preset root: these are made by
                //  the page in bulk and would otherwise bury a user's own
                //  patches among hundreds of one-off conversions.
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
        }

        //  Audition a node by index. The click handler calls this, and so does the
        //  control port: a hand on a mouse is not something a verification can
        //  be built on, and "click node 3 of strand 1" is a thing an agent
        //  driving this page will want to say too.
        void pickNode (int strand, int node)
        {
            applyGrownNode (strand, node);
        }

        void setBranch (const juce::String& text, bool wavetable)
        {
            branch_        = text;
            branchIsTable_ = wavetable;
            refreshBuildButtonText();
            repaint (readoutR_);
        }

        //  Which oscillator the next GROW starts from. Set from the control port
        //  while the branches are being compared; the button that flips it by
        //  hand arrives with the genome that makes the synth branch worth the
        //  name (see docs/SAMPLE2PRESET.md 17).
        //
        //  sample: the recording cut into slot 0's frames, genome = the table's
        //  playback controls - every node is a way of playing the recording.
        //
        //  shapes: the engine's own wave shapes in slot 0, same genome - the
        //  recording is only the target, but a node is still described in terms
        //  of where an envelope walks a table.
        //
        //  synth: the engine's own wave shapes, and the synthesizer's own genome
        //  (unison, phase distortion, a second oscillator, filter model,
        //  envelope shape). This is the one where a node is a patch somebody can
        //  read, keep and edit afterwards.
        enum class GrowSource { sample, shapes, synth };

        static GrowSource sourceFromName (const juce::String& name)
        {
            return name.equalsIgnoreCase ("shapes") ? GrowSource::shapes
                 : name.equalsIgnoreCase ("synth")  ? GrowSource::synth
                                                    : GrowSource::sample;
        }

        void setGrowSource (const juce::String& name)
        {
            growSource_ = sourceFromName (name);
            repaint (growR_);
        }

        juce::String growSourceName() const
        {
            return growSource_ == GrowSource::shapes ? "shapes"
                 : growSource_ == GrowSource::synth  ? "synth" : "sample";
        }

        //  The TABLE card's plan strip, by name: "build", "shapes", "sample",
        //  "splice", "synth". The five states a click on the strip lands in,
        //  reachable without a mouse - same reason setSource and setGrowSource
        //  exist, and the same seam the control port uses.
        //
        //  Returns false for a name it does not know rather than falling back
        //  to a default: a typo that silently grows a different table is a
        //  measurement of the wrong thing.
        bool setTablePlanByName (const juce::String& name)
        {
            const int plan = tablePlanFromName (name);

            if (plan < 0)
                return false;

            setTablePlan (plan);
            return true;
        }

        juce::String tablePlanTitle() const
        {
            return juce::String (tablePlanName (tablePlan()));
        }

        //  How many frames a candidate may slide before being graded. 0 is the
        //  strict ruler. Clamped rather than trusted: a caller asking for a
        //  second of slack is asking for a different measurement, not a bigger
        //  number, and the guard inside distanceShifted caps it at a quarter of
        //  the window anyway.
        void setGrowAlign (int frames)
        {
            growAlign_ = juce::jlimit (0, 25, frames);
            repaint (growR_);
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
            b["worstBand"]   = worstBandIndex_ + 1;

            // ---- the GROW tree ----
            //  Read back as a tree rather than as four strings because the
            //  verification has to ask the same questions the picture does: how
            //  many strands, how many nodes on each, what each node costs and
            //  which organ it grows. Counting circles in a screenshot answers
            //  none of them.
            b["growState"] = growState_ == GrowState::running ? "running"
                           : growState_ == GrowState::done    ? "done"
                           : growState_ == GrowState::failed  ? "failed" : "idle";
            b["growSource"]  = growSourceName().toStdString();

            //  The TABLE card's strip, read back as the thing it is: which of
            //  the five plans is lit, and the note the next GROW will play the
            //  table at. Both are needed - a plan with no note cannot say
            //  whether the ceiling was sane, and a note with no plan cannot say
            //  whether it applied at all.
            b["tablePlan"] = juce::String (tablePlanName (tablePlan())).toLowerCase().toStdString();
            b["tableMode"] = growTableMode_ == 0 ? "shapes"
                           : growTableMode_ == 1 ? "sample" : "splice";
            b["tableNote"] = previewNoteHz();
            b["growAlign"]   = growAlign_;
            b["growTrimFrames"] = growTrimFrames_;
            b["growDone"]    = growDone_;
            b["growTotal"]   = growTotal_;
            b["growRenders"] = growRenders_;
            b["growSeconds"] = growSeconds_;
            b["growSeedDb"]  = growSeedDb_;
            b["growRootDb"]  = growRootDb_;
            b["growBestDb"]  = growBestDb_;
            b["growBoxScores"] = growBoxScores_;
            b["growBestStrictDb"] = growBestStrictDb_;
            b["growBestShift"]    = growBestShift_;
            b["growMinHeard"]  = growMinHeard_;
            b["growMeanHeard"] = growMeanHeard_;
            b["picked"]      = pickedStrand_ >= 0 && pickedStrand_ < (int) strandsUi_.size()
                                 ? (juce::String (strandsUi_[(size_t) pickedStrand_].gene)
                                       + " " + juce::String (pickedNode_ + 1)).toStdString()
                                 : std::string();

            //  The two genomes in engine units, side by side. Without this the
            //  page can only say how far it got, not what it turned: a tree that
            //  ends 0.1 dB below its seed and one that ends 8 dB below look the
            //  same in a screenshot once the strand labels are the only clue, and
            //  "which knob did it actually turn" is the first question anyone
            //  asks of a grown patch.
            {
                const auto seedReal = osgrow::toReal (growSeedVec_, growGenes_);
                const auto bestReal = osgrow::toReal (growBestVec_, growGenes_);

                nlohmann::json seed = nlohmann::json::object();
                nlohmann::json best = nlohmann::json::object();

                for (size_t i = 0; i < growGenes_.size(); ++i)
                {
                    if (i < seedReal.size())
                        seed[growGenes_[i].name] = seedReal[i];
                    if (i < bestReal.size())
                        best[growGenes_[i].name] = bestReal[i];
                }

                b["growSeedGenome"] = seed;
                b["growBestGenome"] = best;
            }

            //  What one step along each gene costs, from the root. A strand of
            //  five flat nodes is ambiguous: the gene may be dead, or the root
            //  may be a local optimum in that direction. These two numbers per
            //  gene are the difference.
            {
                nlohmann::json probes = nlohmann::json::array();

                for (size_t i = 0; i < growGenes_.size(); ++i)
                {
                    nlohmann::json p = nlohmann::json::object();
                    p["gene"] = growGenes_[i].name;

                    if (i < growProbeDb_.size())
                    {
                        p["plus"]  = growProbeDb_[i][0];
                        p["minus"] = growProbeDb_[i][1];
                    }

                    probes.push_back (p);
                }

                b["growProbes"] = probes;
            }
            {
                nlohmann::json strands = nlohmann::json::array();

                for (const auto& st : strandsUi_)
                {
                    nlohmann::json s = nlohmann::json::object();
                    s["gene"]   = st.gene.toStdString();
                    s["closer"] = st.closer;
                    s["nodes"]  = nlohmann::json::array();

                    for (const auto& n : st.nodes)
                    {
                        nlohmann::json j = nlohmann::json::object();
                        j["t"]  = n.t;
                        j["db"] = n.db;
                        j["best"] = n.best;
                        s["nodes"].push_back (j);
                    }

                    strands.push_back (s);
                }

                b["strands"] = strands;
            }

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
            repaint (footR_); repaint (statusR_);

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
                growBtn_.setEnabled (false);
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

            if (autoBuild_ || quickMode_)
            {
                autoBuild_ = false;

                //  One turn later, so the readout is on screen before the render
                //  freezes it: a page that goes still with empty panels reads as
                //  a hang.
                //
                //  force = true: the CONFIRM REPLACE press exists to protect a
                //  patch the user built by hand, and in quick mode there is no
                //  hand in it - the file they just dropped is the whole intent.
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
                repaint (footR_); repaint (statusR_);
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
                repaint (footR_); repaint (statusR_);
                return;
            }

            armed_ = false;
            stopTimer();
            refreshBuildButtonText();

            //  The cut frequency and the playing note are ONE number, fixed here.
            //
            //  A table frame holds one cycle, so cutting at the detected f0 makes
            //  the note's fundamental the lowest thing the table can carry. That
            //  is right for a pitched recording and wrong for a comb-filtered hit
            //  or a noise burst, where detectPitch reports a spacing rather than
            //  a pitch: comb measures f0 1574 Hz while everything under 88 Hz is
            //  the loud part, so the patch came out with -122 dB across B1-B4 -
            //  58.9 dB worst band, a preset with no bass at all, saved without a
            //  word of warning.
            //
            //  tablePlayF0() is the same answer GROW already used and the same
            //  number the TABLE card prints, so the cut, the note and what the
            //  page says cannot drift apart. An edited f0 wins over all of it:
            //  the user typing a number is the user choosing the cut.
            playF0_ = f0Edited_ && f0_ > 0.0 ? f0_ : tablePlayF0();

            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));

            if (reader == nullptr || reader->lengthInSamples <= 0)
            {
                status_ = "cannot read " + file.getFileName();
                repaint (footR_); repaint (statusR_);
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
                repaint (footR_); repaint (statusR_);
                return;
            }

            //  kWavetableSplice, cut at the period the analysis measured. The
            //  style alone does NOT give a period-synchronous cut - vital's
            //  splice path leaves FileSource's window at 2048 samples and never
            //  calls detectPitch (see the banner in WavetableImport.h), so the
            //  period has to be passed in or a 220 Hz pluck comes out about 10x
            //  too high. An edited F0 wins over the measured period: the user
            //  changing the number is the user saying which pitch to cut at.
            //
            //  What is NOT passed in any more is the raw measured period. The
            //  measured one describes the loudest periodic thing in the file,
            //  which is the note only when the file has a note; playF0_ above is
            //  the number this patch is played at, and a window shorter than
            //  sampleRate / playF0_ cannot carry the fundamental. Deriving the
            //  window from playF0_ is what makes "cut" and "play" the same
            //  statement rather than two numbers that happen to agree on plucks.
            const double periodSamples = (playF0_ > 0.0 && analysedRate_ > 0.0)
                                       ? analysedRate_ / playF0_
                                       : periodSamples_;

            const int loaded = oswt::applyAudioFile (*creator, *reader,
                                                    WavetableCreator::kWavetableSplice,
                                                    file.getFileNameWithoutExtension(),
                                                    periodSamples);

            if (loaded <= 0)
            {
                status_ = "the table came out empty";
                repaint (footR_); repaint (statusR_);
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
                repaint (footR_); repaint (statusR_);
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
                repaint (footR_); repaint (statusR_);
                return;
            }

            if (! doc.is_object() || ! doc.value ("ok", false) || doc.count ("bandsDb") == 0)
            {
                status_ = "measurement failed: "
                        + juce::String (doc.value ("error", std::string ("no bands")));
                repaint (footR_); repaint (statusR_);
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
            //  act on. Both sides are floored at -60 dB first: without it a band
            //  that is silent in both measurements reports the difference between
            //  two readings of nothing, and the number stops describing the
            //  sound (measured: a near-perfect match once read 98 dB).
            float worst = 0.0f;
            int worstBand = 0;

            for (size_t i = 0; i < bands.size(); ++i)
            {
                //  Floored at -60 dB on both sides before subtracting. A band
                //  that is silent in both measurements used to report the
                //  difference between two readings of "nothing" - 80 dB and up -
                //  and outvote every band that carried the sound; a nearly
                //  perfect match was reported as 98 dB worst. Same floor the
                //  search uses, because it is the same question.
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

            //  ERRA_SYNTH_MATCH_GROW: press GROW itself, one turn later so the
            //  bands land on screen first. A tree takes half a minute and a page
            //  that goes still with one panel empty reads as a hang.
            if (autoGrow_ && ! autoGrew_)
            {
                autoGrew_ = true;
                juce::Component::SafePointer<MatchPage> safe (this);

                juce::MessageManager::callAsync ([safe]
                {
                    if (auto* page = safe.getComponent())
                        page->startGrow();
                });
            }
        }

        // ====================================================================
        //  GROW — the field of candidates, Synplant 2 style.
        //
        //  The search is osgrow::grow (MatchGrow.h): a Halton fill of the box,
        //  descent, one probe each way along every gene, three strands along the
        //  highest gain-per-cost organs and one along the gradient, five nodes
        //  each, then a refine on the genes the strand heads disagreed about.
        //
        //  What lives here is everything that makes it playable rather than
        //  printable: the genome it writes, the tree it hands back, the hit boxes
        //  a click lands in, and the one rule the page enforces - a node you can
        //  click is a patch you can hear *now*, so the bands and the wav are
        //  re-measured to match instead of describing the node before it.
        //
        //  Why the tree is vertical ladders rather than a branching organism:
        //  the page is a measurement surface, and "further up this column" is
        //  read the same way a rail is read. Four columns also fit the wide, short
        //  strip the page has for them; an organic radial tree needs a square.
        // ====================================================================

        //  The recording's own feature vector is the target. Read here rather than
        //  through ossample::analyzeFile because the search's distance is a
        //  distance between these features, not between bands and numbers.
        static bool readMonoFile (const juce::File& file, std::vector<float>& mono, double& rate)
        {
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();

            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));

            if (reader == nullptr || reader->lengthInSamples <= 0)
                return false;

            const auto limit = (juce::int64) (reader->sampleRate * 30.0);
            const int n = (int) juce::jlimit ((juce::int64) 1, limit, reader->lengthInSamples);

            juce::AudioBuffer<float> buffer ((int) juce::jmax (1u, reader->numChannels), n);
            buffer.clear();
            reader->read (&buffer, 0, n, 0, true, true);

            const int channels = buffer.getNumChannels();
            mono.assign ((size_t) n, 0.0f);

            for (int ch = 0; ch < channels; ++ch)
                for (int i = 0; i < n; ++i)
                    mono[(size_t) i] += buffer.getSample (ch, i);

            for (float& v : mono)
                v /= (float) channels;

            rate = reader->sampleRate;
            return true;
        }

        float readControl (const std::string& name)
        {
            //  The engine's own map, not the plugin-domain bridge: a genome is
            //  written in engine units (setControlValue clamps to the engine's
            //  range) and reading it back in plugin units would put the seed in a
            //  different space from every candidate.
            auto& controls = proc_.engine().getControls();
            auto it = controls.find (name);

            return it != controls.end() && it->second != nullptr ? it->second->value()
                                                                 : 0.0f;
        }

        //  One genome, written through the single write path. The pinned values go
        //  with it every time: the frame envelope has to walk and stay, and the
        //  filter has to be open, or three of the thirteen genes are silent and
        //  the search is optimising noise.
        void applyGenome (const std::vector<float>& unit)
        {
            const auto real = osgrow::toReal (unit, growGenes_);

            for (size_t i = 0; i < growGenes_.size() && i < real.size(); ++i)
            {
                //  A gene with no control name is not a control. setControlValue
                //  on an empty name fails silently on this engine, and a silent
                //  write is exactly the failure mode that made three dead genes
                //  look like three flat axes in docs 18.10.
                if (growGenes_[i].control.empty())
                    continue;

                proc_.setControlValue (growGenes_[i].control, real[i]);
            }

            //  The pins have to match the genome. pinned() carries
            //  `filter_1_model = 0` so the sample branch's cutoff stays
            //  predictable, and that one line silently erased the synth genome's
            //  FMODEL gene on every candidate: the search wrote a model and then
            //  overwrote it three lines later. Measured - FMODEL came out at 0
            //  for all 258 renders of a run whose genome said it was a gene.
            const auto& pins = growSource_ == GrowSource::synth ? osgrow::pinnedSynth()
                                                                : osgrow::pinned();

            for (const auto& p : pins)
                proc_.setControlValue (p.first, p.second);

            //  The table modifier last, and outside the control loop, because it
            //  is a rebuild rather than a write. Doing it here is what makes a
            //  grown node a patch: the wavetable in the engine ends up holding
            //  the folded harmonics, the preset save serialises that table, and
            //  the number stops depending on whichever candidate happened to
            //  render last. Without this line a genome is 3.9601 in the tree and
            //  3.7067 when clicked, because only the search's own render path
            //  knew about fold.
            if (growFoldIndex_ >= 0 && growFoldIndex_ < (int) real.size())
            {
                const float fold = real[(size_t) growFoldIndex_];
                growFoldNow_->store (fold);

                juce::String why;

                if (! proc_.installShapedTable (0.0f, 0.0f, fold, false, why))
                    status_ = "the table could not be rebuilt: " + why;
            }
        }

        void startGrow()
        {
            if (growState_ == GrowState::running)
                return;

            auto refuse = [this] (const juce::String& why)
            {
                growState_ = GrowState::failed;
                status_ = why;
                repaint();
            };

            if (! analysed_ || filePath_.isEmpty())
            {
                refuse ("load and build a recording first");
                return;
            }

            //  A recording with no period was loaded as a sample: there is no
            //  table, so there is no frame axis for a strand to run along. The
            //  shapes and synth branches are the exception - they bring their own
            //  table, so they need a target to measure against and nothing else.
            if (! branchIsTable_ && growSource_ == GrowSource::sample)
            {
                refuse ("no table to grow from - this recording plays as a sample");
                return;
            }

            std::vector<float> mono;
            double rate = 0.0;

            if (! readMonoFile (juce::File (filePath_), mono, rate)
                || mono.size() < (size_t) osgrow::kFftSize)
            {
                refuse ("cannot measure " + juce::File (filePath_).getFileName());
                return;
            }

            auto target = osgrow::featuresOf (mono.data(), (int) mono.size(), rate, 2.0);

            if (! target.valid())
            {
                refuse ("the recording is shorter than two seconds - too short to grow against");
                return;
            }

            //  A candidate starts the instant the note is sent; a recording
            //  starts wherever the recorder was running. Comparing the two from
            //  frame zero charges the patch for the recording's lead-in - on the
            //  speech source that was 24 dB, all of it silence. See
            //  osgrow::trimLead.
            growTrimFrames_ = growTrimLead_ ? osgrow::trimLead (target) : 0;

            //  The shapes branch: replace slot 0's frames with the engine's own
            //  wave shapes before anything is rendered. Done here rather than in
            //  the worker because a table swap belongs on the message thread -
            //  the same rule a preset load follows - and because a swap inside
            //  the render loop would be a swap the audio thread could see half
            //  finished.
            //
            //  It also moves what SEED means, on purpose: the seed vector is the
            //  control values that are loaded now, unchanged, so seedDb becomes
            //  "your settings, on a synth oscillator" - the number the strands
            //  have to beat for the tree to be worth anything.
            if (growSource_ != GrowSource::sample)
            {
                juce::String why;

                //  The note, decided before the table: a frame is one cycle, so
                //  the note is the lowest frequency the table can carry. Zero
                //  means "shapes", where the pitch stays the analysed f0.
                playF0_ = growTableMode_ != 0 ? tablePlayF0() : 0.0;

                //  Three palettes, two branches. `shapes` is the engine's six
                //  static waves; `sample` is the recording's own cycles; `splice`
                //  is consecutive grains with no pitch detection. Both recording
                //  palettes get playF0_ as their window divisor. They swap here
                //  rather than in the worker for the same reason a preset load
                //  does: a table swap belongs on the message thread.
                const double tableF0 = playF0_ > 0.0 ? playF0_ : f0_;
                const bool built = growTableMode_ == 0
                                     ? proc_.installPredefinedTable (0, why)
                                     : proc_.installSampleTable (juce::File (filePath_), tableF0,
                                                                 growTableMode_ == 2, why);

                if (! built)
                {
                    refuse (juce::String (growTableMode_ == 2
                                              ? "could not splice the recording into slot 0: "
                                              : growTableMode_ == 1
                                                    ? "could not build the table from the recording: "
                                                    : "could not put the engine's shapes in slot 0: ")
                            + why);
                    return;
                }
            }

            //  Two genomes, and which one is the whole point of the branch.
            //  `synth` keeps the same six shapes in slot 0 but asks the
            //  synthesizer's own parameters instead of the table's playback
            //  controls - see osgrow::synthGenes for why those are not the same
            //  thing.
            if (growSource_ == GrowSource::synth)
            {
                //  Two wires to the same destination, and the genome carries the
                //  amount of each: DEPTH is the one-shot frame envelope, L-AMT is
                //  the repeating LFO. Both slots exist before the genome does,
                //  because a "gene" here is a modulation slot's amount and there
                //  is no name for it until the connection has one.
                const int slot    = proc_.connectModulation ("env_2", "osc_1_wave_frame");
                const int lfoSlot = proc_.connectModulation ("lfo_1", "osc_1_wave_frame");

                if (slot <= 0 || lfoSlot <= 0)
                {
                    refuse ("could not wire the frame envelope and the LFO to the table position");
                    return;
                }

                const std::string depthAmount = "modulation_" + std::to_string (slot) + "_amount";
                const std::string lfoAmount   = "modulation_" + std::to_string (lfoSlot) + "_amount";

                growGenes_ = growLfo_ ? osgrow::synthGenes (depthAmount, lfoAmount)
                                      : osgrow::synthGenes (depthAmount);

                //  With the LFO out of the genome its slot still exists, and a
                //  modulation slot left at whatever amount it had is a wire
                //  nobody is steering. Zero it, so "no LFO genes" means no LFO.
                if (! growLfo_)
                    proc_.setControlValue (lfoAmount, 0.0f);

                for (const auto& p : osgrow::pinnedSynth())
                    proc_.setControlValue (p.first, p.second);
            }
            else
            {
                //  The depth gene is a modulation slot's amount, so the slot has
                //  to exist before the genome has a name for it. connectModulation
                //  is idempotent: a second GROW reuses the connection rather than
                //  making a second one.
                const int slot = proc_.connectModulation ("env_2", "osc_1_wave_frame");

                if (slot <= 0)
                {
                    refuse ("could not wire the frame envelope to the table position");
                    return;
                }

                growGenes_ = osgrow::genes ("modulation_" + std::to_string (slot) + "_amount");

                for (const auto& p : osgrow::pinned())
                    proc_.setControlValue (p.first, p.second);
            }

            //  A reduced genome, if one was asked for. Applied after both
            //  branches so the filter means the same thing on either, and before
            //  the seed is read so the seed carries only the genes that survived.
            if (! growGeneFilter_.isEmpty())
            {
                std::vector<osgrow::Gene> kept;

                for (const auto& g : growGenes_)
                    if (growGeneFilter_.contains (juce::String (g.name.c_str())))
                        kept.push_back (g);

                if (kept.empty())
                {
                    refuse ("that gene list matched none of the genome");
                    return;
                }

                //  A modulation slot whose amount is not a gene any more is a
                //  wire nobody steers: it holds whatever the last GROW left in
                //  it. Zero it, so a reduced genome is reduced and not "reduced
                //  plus one leftover sweep".
                for (const auto& g : growGenes_)
                {
                    if (std::string (g.control).rfind ("modulation_", 0) != 0)
                        continue;

                    bool stillSearched = false;

                    for (const auto& k : kept)
                        if (k.control == g.control)
                            stillSearched = true;

                    if (! stillSearched)
                        proc_.setControlValue (g.control, 0.0f);
                }

                growGenes_ = kept;
            }

            //  Which gene, if any, is a table modifier rather than a control.
            //  Recomputed on every GROW because the sample and shapes branches
            //  have no fold gene: their genomes are the thirteen or so names in
            //  osgrow::genes(), none of which touches the waveform's harmonics.
            growFoldIndex_ = -1;

            //  A sample table's frames cannot be rebuilt by installShapedTable -
            //  that function's base is initPredefinedWaves(), so a fold rebuild
            //  would quietly turn the recording back into six textbook waves and
            //  the A/B would be measuring the old palette in half its renders.
            //  So with a sample table the fold gene is dropped rather than
            //  answered wrongly. Making it survive means caching the FileSource
            //  state and replaying it per candidate; that is a separate change
            //  with its own measurement, not a side effect of this one.
            if (growTableMode_ == 0)
                for (size_t i = 0; i < growGenes_.size(); ++i)
                    if (growGenes_[i].control.empty())
                        growFoldIndex_ = (int) i;

            //  The seed is whatever BUILD left loaded: Synplant's Alt+Restart
            //  behaviour, "grow from where I am". The Halton box inside the search
            //  is the default start; the seed is only where the strands are rooted.
            {
                std::vector<float> seedValues;

                for (const auto& g : growGenes_)
                    seedValues.push_back (readControl (g.control));

                growSeedVec_ = osgrow::fromReal (seedValues, growGenes_);
            }

            //  The seed's fold is zero: whatever is loaded now has an unfolded
            //  table, so "your settings" means the table as it sits. readControl
            //  would have answered 0 for the empty name anyway and fromReal puts
            //  that at the bottom of 0..1, but saying it here keeps seedDb
            //  readable as "your patch, unfolded" rather than as an accident.
            if (growFoldIndex_ >= 0 && growFoldIndex_ < (int) growSeedVec_.size())
                growSeedVec_[(size_t) growFoldIndex_] = -1.0f;

            growFoldNow_->store (0.0f);

            osgrow::Settings settings;
            settings.alignFrames = growAlign_;
            settings.box = juce::jlimit (16, 512, growBox_);
            settings.starts = juce::jlimit (1, 8, growStarts_);
            settings.tolerance = growTolerance_;
            settings.kronecker = growKronecker_;

            strandsUi_.clear();
            pickedStrand_ = pickedNode_ = -1;
            growState_   = GrowState::running;
            growDone_    = 0;
            growTotal_   = 1 + settings.box + 3 * (int) growGenes_.size() * 2 + 1
                         + 2 * (int) growGenes_.size() + settings.strands * settings.nodes
                         + 3 * settings.refineGenes * 2;
            growRenders_ = 0;
            growSeconds_ = 0.0;
            growBtn_.setButtonText ("STOP");
            growBtn_.setTooltip ("Stop growing. A field that was not finished is not drawn.");
            status_ = "growing " + juce::String (settings.strands) + " strands - every node is a render";
            repaint();

            auto cancel = std::make_shared<std::atomic<bool>> (false);
            growCancel_ = cancel;

            juce::Component::SafePointer<MatchPage> safe (this);
            const auto genes = growGenes_;
            const auto seedVec = growSeedVec_;

            //  Copied captures only. The work runs on the pool thread and holds no
            //  pointer to this page - if it did, closing the window mid-tree would
            //  be a use-after-free. What it does hold is a reference to the
            //  processor (which outlives the editor), the cancel flag (set from
            //  here, read between renders), and a SafePointer for the one message
            //  it posts back.
            osgrow::Field field;

            //  The pins belong to the genome, not to the branch the page happens
            //  to be showing. This line used to read osgrow::pinned()
            //  unconditionally, and pinned() carries `filter_1_model = 0` - so
            //  every candidate the search rendered had its FMODEL gene erased
            //  one call after it was written. The page's own applyGenome() had
            //  already been fixed for this; the search path had not, which is why
            //  a genome measured through the button and a genome measured through
            //  the search could disagree.
            const auto pins = growSource_ == GrowSource::synth ? osgrow::pinnedSynth()
                                                               : osgrow::pinned();

            //  The table rebuild bookkeeping, captured by value: which gene is
            //  the modifier (-1 = none) and where to park its current value.
            const int foldIndex = growFoldIndex_;
            const auto foldNow = growFoldNow_;

            field.apply = [&proc = proc_, genes, pins, foldIndex, foldNow] (const std::vector<float>& unit)
            {
                const auto real = osgrow::toReal (unit, genes);

                for (size_t i = 0; i < genes.size() && i < real.size(); ++i)
                {
                    //  Empty control name = a table modifier, not a control.
                    if (genes[i].control.empty())
                        continue;

                    proc.setControlValue (genes[i].control, real[i]);
                }

                for (const auto& p : pins)
                    proc.setControlValue (p.first, p.second);

                //  Parked, not applied: a table rebuild has to happen inside the
                //  render's own pause window - see the prepare hook below and
                //  docs 18.15. Writing it here would rebuild on a live audio
                //  thread, and the rebuild is the one thing this search does
                //  that the engine cannot do under a playing oscillator.
                if (foldIndex >= 0 && foldIndex < (int) real.size())
                    foldNow->store (real[(size_t) foldIndex]);
            };

            //  Which fold is in the table right now. -1 is not a legal fold, so
            //  the first render always rebuilds; after that a candidate whose
            //  fold matches the one already installed skips the rebuild.
            //
            //  This is not a micro-optimisation, it is what makes the box stage
            //  cost the same as it did before fold existed. The box holds its
            //  fold at 0 for every one of its 300 points (MatchGrow.h step 1),
            //  so without this line the search pays 46 ms three hundred times to
            //  rebuild the same unfolded table - measured, 86 s against 56 s for
            //  the identical 25-gene run.
            const auto foldDone = std::make_shared<std::atomic<float>> (-1.0f);

            field.render = [&proc = proc_, note = midiNote(), foldIndex, foldNow, foldDone] (
                               juce::AudioBuffer<float>& out, double& sr)
            {
                //  With a fold gene the render rebuilds slot 0 out of the
                //  engine's shapes, folded by the current candidate, inside the
                //  measurement window. fold 0 rebuilds an unfolded table, which
                //  is what the page already had - measured 3.9600 against the
                //  3.9601 the tree reported, so the rebuild itself is not a
                //  change in the sound.
                std::function<bool ()> prepare;

                if (foldIndex >= 0)
                {
                    prepare = [&proc, foldNow, foldDone]
                    {
                        const float fold = foldNow->load();

                        if (fold == foldDone->load())
                            return true;

                        juce::String ignored;

                        if (! proc.installShapedTable (0.0f, 0.0f, fold, false, ignored))
                            return false;

                        foldDone->store (fold);
                        return true;
                    };
                }

                if (! proc.renderLoadedNote (2.0, note, 0.8f, {}, out, prepare))
                    return false;

                sr = proc.getSampleRate() > 0.0 ? proc.getSampleRate() : 44100.0;
                return true;
            };

            field.cancelled = [cancel] { return cancel->load(); };

            field.progress = [safe, cancel] (int done, int total)
            {
                juce::MessageManager::callAsync ([safe, cancel, done, total]
                {
                    if (cancel->load())
                        return;

                    if (auto* page = safe.getComponent())
                    {
                        page->growDone_  = done;
                        page->growTotal_ = total;
                        page->repaint (page->growR_);
                    }
                });
            };

            analysisPool_.addJob (new MatchJob ("match-grow",
                [safe, field, target, seedVec, genes, settings, cancel]
                {
                    const auto t0 = juce::Time::getMillisecondCounterHiRes();
                    const auto tree = osgrow::grow (field, target, seedVec, genes, settings);
                    const double elapsed =
                        (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;

                    juce::MessageManager::callAsync ([safe, tree, elapsed, cancel]
                    {
                        //  A tree that was stopped part-way is not drawn: half a
                        //  field would look like a field with fewer strands, and
                        //  the user pressed STOP, not "give me three".
                        if (cancel->load())
                            return;

                        if (auto* page = safe.getComponent())
                            page->applyTree (tree, elapsed);
                    });
                }), true);
        }

        void cancelGrow()
        {
            if (growCancel_ != nullptr)
                growCancel_->store (true);

            growState_ = GrowState::idle;
            growBtn_.setButtonText ("GROW");
            status_ = "stopped before the field was finished";
            repaint();
        }

        void applyTree (const osgrow::Tree& tree, double elapsed)
        {
            growRenders_ = tree.renders;
            growSeconds_ = elapsed;
            growBestVec_ = tree.bestVec;
            growSeedDb_  = tree.seedDb;
            growRootDb_  = tree.rootDb;
            growBestDb_  = tree.bestDb;
            growBestStrictDb_ = tree.bestStrictDb;
            growBestShift_    = tree.bestShift;
            growMinHeard_  = tree.minHeard;
            growMeanHeard_ = tree.meanHeard;
            growProbeDb_   = tree.probeDb;
            growBoxScores_ = tree.boxScores;

            strandsUi_.clear();
            float worst = tree.bestDb;

            for (const auto& st : tree.strands)
            {
                GrowStrand s;
                s.gene   = juce::String (st.gene);
                s.closer = st.closer;

                for (size_t k = 0; k < st.nodes.size(); ++k)
                {
                    GrowNode n;
                    n.t    = st.nodes[k].t;
                    n.db   = st.nodes[k].db;
                    n.best = (int) k == st.bestNode;
                    n.vec  = st.nodes[k].vec;
                    s.nodes.push_back (std::move (n));
                    worst = juce::jmax (worst, st.nodes[k].db);
                }

                strandsUi_.push_back (std::move (s));
            }

            growWorstDb_ = worst;
            growState_ = strandsUi_.empty() ? GrowState::failed : GrowState::done;
            growBtn_.setButtonText ("GROW");
            growBtn_.setTooltip ("Grow another field from the patch that is loaded now.");

            if (growState_ == GrowState::failed)
            {
                status_ = "the search stopped before it had a strand";
                repaint();
                return;
            }

            //  The winner is loaded, because a tree whose best node exists and is
            //  not what you hear is a picture of a patch you do not have. Then the
            //  bands are re-measured on it, so the wav SAVE writes and the rails
            //  beside them describe the sound the tree points at.
            applyGenome (tree.bestVec);
            measureRenderedBands();

            status_ = "grew " + juce::String ((int) strandsUi_.size()) + " strands  ·  "
                    + juce::String (growSeedDb_, 1) + juce::String::fromUTF8 (" \xe2\x86\x92 ")
                    + juce::String (growBestDb_, 1) + " dB  ·  "
                    + juce::String (growRenders_) + " renders in "
                    + juce::String (growSeconds_, 1) + " s  ·  click a node to hear it";

            layoutGrow();
            repaint();
        }

        void applyGrownNode (int s, int k)
        {
            if (s < 0 || s >= (int) strandsUi_.size())
                return;

            auto& st = strandsUi_[(size_t) s];

            if (k < 0 || k >= (int) st.nodes.size())
                return;

            applyGenome (st.nodes[(size_t) k].vec);
            pickedStrand_ = s;
            pickedNode_   = k;

            //  One render, the same one BUILD makes: the bands and the wav on this
            //  page have to describe what is playing now, not the node before it.
            measureRenderedBands();

            status_ = "hearing " + st.gene + " node " + juce::String (k + 1) + "  ·  "
                    + juce::String (st.nodes[(size_t) k].db, 2) + " dB from the source";
            repaint();
        }

        //  Geometry, once, where it can be shared by paint and by the hit test.
        //  The columns are equal because the strands are equally important; the
        //  baseline is shared because every strand grows from the same node - that
        //  is the whole reason "further along" means "more of one thing".
        void layoutGrow()
        {
            growPlotR_ = {};

            if (growR_.isEmpty())
                return;

            auto inner = growR_.reduced (10, 8);
            inner.removeFromTop (kHeaderH + 4);

            if (inner.getWidth() <= 0 || inner.getHeight() <= 0)
                return;

            growPlotR_ = inner;
            const auto rf = growPlotR_.toFloat();
            const float labelH = 15.0f;
            const float baseY  = rf.getBottom() - 12.0f;
            const float usable = juce::jmax (8.0f, baseY - (rf.getY() + labelH));
            const int n = (int) strandsUi_.size();

            if (n <= 0)
                return;

            const float colW = rf.getWidth() / (float) n;

            for (int i = 0; i < n; ++i)
            {
                auto& st = strandsUi_[(size_t) i];
                const float cx = rf.getX() + colW * ((float) i + 0.5f);

                for (auto& node : st.nodes)
                {
                    const float y = baseY - node.t * usable;
                    node.centre = { cx, y };
                    node.hit = juce::Rectangle<float> (cx - 11.0f, y - 11.0f, 22.0f, 22.0f);
                }
            }
        }

        bool pickNodeAt (juce::Point<int> position, int& outStrand, int& outNode) const
        {
            const auto p = position.toFloat();

            for (int s = 0; s < (int) strandsUi_.size(); ++s)
                for (int k = 0; k < (int) strandsUi_[(size_t) s].nodes.size(); ++k)
                    if (strandsUi_[(size_t) s].nodes[(size_t) k].hit.contains (p))
                    {
                        outStrand = s;
                        outNode   = k;
                        return true;
                    }

            return false;
        }

        void paintGrow (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            const auto rf = area.toFloat();
            g.setColour (kPlotBg);
            g.fillRoundedRectangle (rf, 4.0f);

            const bool running = growState_ == GrowState::running;

            //  ---- still growing ----
            if (strandsUi_.empty())
            {
                g.setFont (labelFont (metrics::kFontCaption));

                if (running)
                {
                    const float t = growTotal_ > 0
                                      ? juce::jlimit (0.0f, 1.0f, (float) growDone_ / (float) growTotal_)
                                      : 0.0f;

                    g.setColour (kOffText.withAlpha (0.75f));
                    g.drawText ("searching " + juce::String (growDone_) + " / "
                                    + juce::String (growTotal_) + " renders",
                                area, juce::Justification::centred, false);

                    auto bar = rf.reduced (rf.getWidth() * 0.18f, 0.0f)
                                 .withHeight (3.0f).withY (rf.getBottom() - 12.0f);
                    g.setColour (kBorder.withAlpha (0.3f));
                    g.fillRoundedRectangle (bar, 1.5f);
                    g.setColour (kAccentEngine.base.withAlpha (0.85f));
                    g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * t), 1.5f);
                }
                else
                {
                    g.setColour (kOffText.withAlpha (0.45f));
                    g.drawText ("grow a field of candidates from this patch",
                                area, juce::Justification::centred, false);
                    g.setColour (kOffText.withAlpha (0.3f));
                    g.drawText ("each node is a whole preset - click one to hear it",
                                area.withTrimmedTop (area.getHeight() / 2 + 2)
                                    .withHeight (14),
                                juce::Justification::centredTop, false);
                }

                return;
            }

            const auto plot = growPlotR_.isEmpty() ? area : growPlotR_;
            const auto pf = plot.toFloat();
            const float labelH = 15.0f;
            const float baseY  = pf.getBottom() - 12.0f;
            const float usable = juce::jmax (8.0f, baseY - (pf.getY() + labelH));
            const int n = (int) strandsUi_.size();
            const float colW = pf.getWidth() / (float) n;

            //  How a node's colour reads: brightness is "how close to the source",
            //  and the scale is the range actually in front of the user rather
            //  than 0..60 - otherwise four nodes within 2 dB of each other would
            //  all be the same shade of dark.
            const float span = juce::jmax (1.0f, growWorstDb_ - growBestDb_);

            //  The shared root: one baseline, because all four strands grow from
            //  the same node.
            g.setColour (kBorder.withAlpha (0.45f));
            g.fillRect (juce::Rectangle<float> (pf.getX() + 8.0f, baseY, pf.getWidth() - 16.0f, 1.0f));

            for (int i = 0; i < n; ++i)
            {
                const auto& st = strandsUi_[(size_t) i];
                const auto accent = st.closer ? kAccentOsc.base : kAccentEngine.base;
                const float cx = pf.getX() + colW * ((float) i + 0.5f);

                if (st.nodes.empty())
                    continue;

                //  The spine, from the root to the last node: the strand is one
                //  direction, so it is one line.
                g.setColour (accent.withAlpha (0.32f));
                g.drawLine (cx, baseY, cx, st.nodes.back().centre.y, 1.4f);

                //  The root itself, hollow: it is where the search stopped, not a
                //  candidate - the nodes above it are.
                g.setColour (accent.withAlpha (0.55f));
                g.drawEllipse (cx - 2.5f, baseY - 2.5f, 5.0f, 5.0f, 1.0f);

                for (int k = 0; k < (int) st.nodes.size(); ++k)
                {
                    const auto& node = st.nodes[(size_t) k];
                    const float q = juce::jlimit (0.0f, 1.0f,
                                                  1.0f - (node.db - growBestDb_) / span);
                    const bool picked = pickedStrand_ == i && pickedNode_ == k;

                    g.setColour (accent.withAlpha (0.30f + 0.60f * q));
                    //  Size as well as brightness: on a pale skin a 0.3 alpha
                    //  difference between two 8 px dots is not readable across
                    //  four columns, and "which node is closest" is the one
                    //  question this picture has to answer without a number.
                    const float radius = 3.2f + 1.6f * q;
                    g.fillEllipse (node.centre.x - radius, node.centre.y - radius,
                                   radius * 2.0f, radius * 2.0f);

                    if (node.best)
                    {
                        g.setColour (accent.withAlpha (0.85f));
                        g.drawEllipse (node.centre.x - 7.2f, node.centre.y - 7.2f, 14.4f, 14.4f, 1.2f);
                    }

                    if (picked)
                    {
                        g.setColour (kBodyText.withAlpha (0.9f));
                        g.drawEllipse (node.centre.x - 10.0f, node.centre.y - 10.0f, 20.0f, 20.0f, 1.4f);
                    }
                }

                //  The organ this strand grows. Naming it is the one thing a
                //  principal axis could never do, and the reason the search was
                //  rewritten in terms of gene probes.
                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (accent.withAlpha (0.90f));
                g.drawText (st.gene,
                            juce::Rectangle<float> (pf.getX() + colW * (float) i,
                                                    pf.getY(), colW, labelH).toNearestInt(),
                            juce::Justification::centred, false);
            }

            //  The numbers, small and at the foot: what the search bought, and
            //  what it cost. They are evidence, not a score - the point of the
            //  picture above them is that a node 2 dB worse can be the one you
            //  want, and a headline number cannot say that.
            g.setFont (labelFont (metrics::kFontCaption));
            g.setColour (kOffText.withAlpha (0.55f));
            g.drawText ("SEED " + juce::String (growSeedDb_, 1)
                            + juce::String::fromUTF8 ("  \xe2\x86\x92  BEST ")
                            + juce::String (growBestDb_, 1) + " dB"
                            + (growAlign_ > 0
                                 ? " (slide " + juce::String (growBestShift_) + "f)"
                                 : "")
                            + "   ·   " + juce::String (growRenders_) + " renders"
                            + "   ·   " + juce::String (growSeconds_, 1) + " s",
                        juce::Rectangle<int> (plot.getX() + 2, (int) baseY + 1,
                                              plot.getWidth() - 4, 12),
                        juce::Justification::centredLeft, false);
        }

        void setGrowOpen (bool open)
        {
            if (open == growOpen_)
                return;

            //  A running search cannot be folded away: STOP lives in that
            //  header, and a page that hides its own stop button while it works
            //  is a page you have to sit and wait for. Folding is for reading,
            //  not for abandoning.
            if (! open && growState_ == GrowState::running)
                return;

            growOpen_  = open;
            growBarHot_ = false;

            //  A relayout, not a repaint of two rectangles: the fold moves the
            //  bands from the full page width to 46% of a strip, which is most
            //  of the page anyway - and the plan strip appears or disappears
            //  inside the TABLE card with it.
            resized();
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            //  The fold first, and before anything else: while the tree is shut
            //  the whole bar is the target and nothing can be under it, and
            //  while it is open the chevron sits where no node is drawn.
            if (growFoldRect().contains (e.getPosition())
                 || (! growOpen_ && growBarR_.contains (e.getPosition())))
            {
                setGrowOpen (! growOpen_);
                return;
            }

            //  The plan strip next: it is a row of targets inside the TABLE
            //  card, and a click on it is a click on the strip even if a node's
            //  hit box from a previous tree happens to overlap the card.
            if (const int plan = tablePaletteHit (e.getPosition()); plan >= 0)
            {
                setTablePlan (plan);
                return;
            }

            int s = -1, k = -1;

            if (pickNodeAt (e.getPosition(), s, k))
                applyGrownNode (s, k);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const bool overFold = growFoldRect().contains (e.getPosition())
                                   || (! growOpen_ && growBarR_.contains (e.getPosition()));

            if (overFold != growBarHot_)
            {
                growBarHot_ = overFold;
                repaint (growOpen_ ? growR_ : growBarR_);
            }

            int s = -1, k = -1;

            setMouseCursor (overFold || tablePaletteHit (e.getPosition()) >= 0
                              || pickNodeAt (e.getPosition(), s, k)
                                ? juce::MouseCursor::PointingHandCursor
                                : juce::MouseCursor::NormalCursor);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (growBarHot_)
            {
                growBarHot_ = false;
                repaint (growOpen_ ? growR_ : growBarR_);
            }

            setMouseCursor (juce::MouseCursor::NormalCursor);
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
        //
        //  loadAfter: the file just written becomes the sound the synth is
        //  making. Without it the page would have saved a preset the engine is
        //  not playing - which is what "generate a preset" meant before this,
        //  and why the result had to be found in a browser and loaded by hand.
        void writeBundle (const juce::File& file, bool loadAfter = false)
        {
            if (! proc_.savePreset (file))
            {
                status_ = "could not save " + file.getFileName();
                repaint (footR_); repaint (statusR_);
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

            //  One of the three formats cannot carry the table. A .vital and an
            //  .errasynth both store the creator's state, and for a table cut
            //  from audio that state includes the PCM (FileSource::stateToJson
            //  base64s it) - measured, not assumed: a build whose source wav was
            //  renamed away still reloads to the same eight bands, 0.00 dB apart.
            //  A .fxp is Serum 1's format and keeps a wavetable *name*
            //  (FxpExporter.h), so it always lands on the other machine as a
            //  missing table. Saying that in the reply is cheaper than the bug
            //  report it prevents.
            const bool tableTravels = ! file.hasFileExtension ("fxp");
            ex["table_carried"] = tableTravels;

            doc["export"]  = ex;

            jsonOut.replaceWithText (juce::String (doc.dump (2)));

            status_ = haveWav
                ? "saved " + file.getFileName() + " + .wav + .match.json"
                : "saved " + file.getFileName() + " - no wav, press BUILD again";

            if (! tableTravels)
                status_ += "  ·  a .fxp names its table, it does not carry it";

            //  Reload through the same path the preset browser uses, so what is
            //  playing afterwards is the file on disk and not a second copy of
            //  the state that happens to still be in memory. If the reload
            //  fails, the page says so instead of claiming a preset it did not
            //  actually install.
            if (loadAfter)
            {
                if (proc_.importPreset (file))
                    //  The path, not just the name: this is the sentence a user
                    //  reads to find the file again, and "Presets/Match" is the
                    //  only part of it they need to remember.
                    status_ = "converted " + juce::String (juce::roundToInt (durSec_ * 1000.0))
                            + " ms  →  \"" + file.getFileNameWithoutExtension()
                            + "\"  ·  saved in " + file.getParentDirectory().getFileName()
                            + "  ·  now playing";
                else
                    status_ += "  ·  but the synth could not load it back: "
                             + proc_.lastImportMessage;
            }

            repaint (footR_); repaint (statusR_);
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

            //  The right column is a card of actions on top and a card of
            //  numbers under it, and it is measured from the top: what just
            //  happened and what to do next is the first thing read after a
            //  drop, while PERIODICITY and CENTROID are the footnote.
            //
            //  The height is whatever three ranked buttons leave over. It is
            //  computed, not picked, because the sentence in the CONVERT card
            //  wraps and the buttons do not - a fixed status height would either
            //  clip a long message or leave a hole under a short one.
            const int actionsH = juce::jlimit (kActionsMin, kActionsH, (int) (getHeight() * 0.34f));

            footR_ = r.removeFromBottom (kFootH);
            r.removeFromBottom (2);

            //  The bottom of the page is one decision now: is the tree showing.
            //  Open, it takes the wider share of a 30% strip, because four
            //  strands need horizontal room and eight rails read fine when
            //  narrow. Collapsed, the bands take the whole width and the tree
            //  is kGrowBarH tall - the same trade the page always made, made
            //  explicit instead of hidden behind a card that starts empty.
            if (growOpen_)
            {
                const int bottomH = juce::jlimit (126, kBottomH, (int) (getHeight() * 0.30f));
                auto bottom = r.removeFromBottom (bottomH);
                growR_ = bottom.removeFromLeft ((int) (bottom.getWidth() * 0.54f));
                bottom.removeFromLeft (kGap);
                bandsR_ = bottom;
                growBarR_ = {};
            }
            else
            {
                growBarR_ = r.removeFromBottom (kGrowBarH);
                r.removeFromBottom (kGap);
                bandsR_ = r.removeFromBottom (juce::jlimit (kBandMinH, kBandMaxH,
                                                           (int) (getHeight() * 0.22f)));
                growR_ = {};
            }

            r.removeFromBottom (kGap);

            auto right = r.removeFromRight (kRightW);
            r.removeFromRight (kGap);

            actionsR_ = right.removeFromTop (actionsH);
            right.removeFromTop (kGap);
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
            //  the card's content and the title is the card's name. The status
            //  block goes above them for the same reason the card moved to the
            //  top of the column - a search's result is read before the next
            //  action, and a result read after three buttons reads as a tooltip.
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

            //  GROW is not a fourth button in the CONVERT card: it is the tree's
            //  own control, so it sits in the tree's own header, where pressing
            //  it is the only thing near the picture it changes. Collapsed, the
            //  control is the bar itself and the button has nowhere to be.
            growBtn_.setVisible (growOpen_);

            if (growOpen_)
            {
                auto head = growR_.reduced (10, 8).removeFromTop (kHeaderH);
                head.removeFromRight (18);          // the fold chevron's slot
                growBtn_.setBounds (head.removeFromRight (juce::jmin (74, head.getWidth()))
                                        .expanded (0, 2));
            }
            else
            {
                growBtn_.setBounds ({});
            }

            layoutGrow();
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

            //  The stack gives up the strip's height to the strip. The stack is
            //  read by thickness and its row height is derived from whatever
            //  area it is given, so 22 px off the bottom makes it denser rather
            //  than broken - which is the reason the strip can live here at all.
            //
            //  The strip is GROW's source picker, so it only exists while GROW
            //  does; collapsed, the stack keeps the 22 px instead of leaving a
            //  gap for a row that is not there.
            {
                auto stack = inner;

                if (growOpen_ && stack.getHeight() > kPaletteH + 8)
                    stack = stack.withTrimmedBottom (kPaletteH + 4);

                paintStack (g, stack);
            }

            if (growOpen_)
                paintTablePalette (g, inner);

            paintCard (g, actionsR_, "CONVERT", inner);
            paintStatus (g, statusR_);

            paintCard (g, readoutR_, "READOUT", inner);
            paintReadout (g, inner);

            //  The tree's title says the two things the picture cannot: whether
            //  it is still growing, and what it grew. The decibel numbers are
            //  drawn inside the plot, small, under the strands - they are
            //  evidence, not the point.
            if (growOpen_)
            {
                juce::String growTitle = "GROW";

                if (growState_ == GrowState::running)
                    growTitle << juce::String::fromUTF8 ("  \xc2\xb7  GROWING ")
                              << juce::String (growDone_) << "/" << juce::String (growTotal_);
                else if (growState_ == GrowState::done)
                    growTitle << juce::String::fromUTF8 ("  \xc2\xb7  ")
                              << juce::String ((int) strandsUi_.size())
                              << (strandsUi_.size() == 1 ? " STRAND" : " STRANDS");
                else if (growState_ == GrowState::failed)
                    growTitle << juce::String::fromUTF8 ("  \xc2\xb7  NO TREE");

                if (pickedStrand_ >= 0 && pickedStrand_ < (int) strandsUi_.size())
                    growTitle << juce::String::fromUTF8 ("  \xc2\xb7  HEARING ")
                              << strandsUi_[(size_t) pickedStrand_].gene
                              << " " << juce::String (pickedNode_ + 1);

                paintCard (g, growR_, growTitle, inner);
                paintGrow (g, inner);
                paintFold (g, growFoldRect(), true);
            }
            else
            {
                paintGrowBar (g, growBarR_);
            }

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
        static constexpr int kBottomH  = 196;
        static constexpr int kHeaderH  = 18;
        static constexpr int kFootH    = 16;
        static constexpr int kPeakCols = 1024;

        //  The CONVERT card: a status block and three ranked buttons.
        //
        //  196 is the height at which the card holds a three-line sentence and
        //  still leaves 32/26/22 for the buttons; 176 is the floor, where the
        //  sentence drops to two lines. The three button heights are the ranks -
        //  32 is a primary action under a finger, 26 a real button, 22 a row
        //  that happens to be pressable - and they are constants rather than a
        //  division because dividing one box three ways is what made the three
        //  of them look equally important.
        static constexpr int kActionsH     = 196;
        static constexpr int kActionsMin   = 176;
        static constexpr int kPrimaryH     = 32;
        static constexpr int kSecondaryH   = 26;
        static constexpr int kTertiaryH    = 22;

        //  The tree collapsed to one line, and what the bands get when it is.
        static constexpr int kGrowBarH = 24;
        static constexpr int kBandMinH = 96;
        static constexpr int kBandMaxH = 150;

        //  Height of the TABLE card's plan strip. Eighteen is what a 10 px
        //  caption needs to be a target twice over - and what the card can give
        //  without the frame stack losing a noticeable node.
        static constexpr int kPaletteH = 18;

        // ---- state ---------------------------------------------------------
        ErraSynthAudioProcessor& proc_;
        juce::AudioFormatManager formats_;
        std::unique_ptr<juce::FileChooser> chooser_;
        std::unique_ptr<juce::FileChooser> saveChooser_;

        juce::TextButton drop_  { "OPEN WAV" };
        juce::TextButton build_ { "BUILD PRESET" };
        //  "AS", because by the time this is pressable the quick path has
        //  already written the default copy - what this button does is choose a
        //  second destination, and a button that says SAVE when the thing is
        //  saved makes a user press it twice.
        juce::TextButton save_  { "SAVE AS..." };

        //  F0's value lives in a Label rather than in paintReadout() so it can
        //  be corrected by hand; paintReadout() draws the name and this draws
        //  the number, which is why the F0 row skips its value below.
        juce::Label f0Label_;

        juce::Rectangle<int> sourceR_, tableR_, readoutR_, actionsR_, bandsR_, footR_;
        //  Where the status sentence is laid inside the CONVERT card. Measured
        //  in resized(), drawn in paintStatus() - it is the one block on the
        //  page whose height is whatever the three buttons leave over, because
        //  the sentence wraps and the buttons do not.
        juce::Rectangle<int> statusR_;
        //  The candidate tree collapsed to one line. Empty when the tree is open.
        juce::Rectangle<int> growBarR_;

        bool dragHot_ = false;
        //  Hover over the folded tree, so the bar reads as pressable before it
        //  is pressed - the only affordance a one-line disclosure has.
        bool growBarHot_ = false;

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

        //  The note a recording table is played at (0 = not a recording table, use
        //  f0_). Set once per GROW from tablePlayF0(); it is also the frame length
        //  installSampleTable is given, so note and table cannot disagree.
        double playF0_ = 0.0;

        //  ERRA_SYNTH_MATCH_NOTE=<Hz> overrides the automatic choice. It exists
        //  to measure the choice itself: the note is not a cosmetic setting on a
        //  recording table, it is the ceiling on what the table can represent.
        double forcedTableF0_ = 0.0;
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
        bool quickMode_ = true;              // drop-to-preset; ERRA_SYNTH_MATCH_QUICK=0 off

        // ---- the GROW tree ---------------------------------------------------
        //  The search behind this is osgrow::grow (MatchGrow.h). What lives here
        //  is the genome it writes, the tree it hands back, and the hit boxes a
        //  click lands in.
        enum class GrowState { idle, running, done, failed };

        struct GrowNode
        {
            float t = 0.0f, db = 0.0f;
            bool best = false;
            std::vector<float> vec;             // normalised genome, [-1,1]
            juce::Point<float> centre;          // where paint put it
            juce::Rectangle<float> hit;         // and where a click lands
        };

        struct GrowStrand
        {
            juce::String gene;                  // the organ this strand grows
            bool closer = false;                // the one that heads at the source
            std::vector<GrowNode> nodes;
        };

        GrowState growState_ = GrowState::idle;
        std::vector<GrowStrand> strandsUi_;
        std::vector<osgrow::Gene> growGenes_;   // filled at GROW: the depth gene's slot is not fixed
        std::vector<float> growSeedVec_;
        std::vector<float> growBestVec_;        // the winner, in genome space
        std::shared_ptr<std::atomic<bool>> growCancel_;

        //  FOLD is a wavetable rebuild, not a control write, so it cannot travel
        //  through applyGenome's setControlValue loop. The search's write path
        //  parks the current candidate's fold here and the render's prepare hook
        //  reads it; both run on the same pool thread, and atomic makes the
        //  message-thread apply path safe as well. -1 means the genome has no
        //  fold gene (sample and shapes branches) and renders leave the table
        //  alone, which is the behaviour every number before 18.15 was taken at.
        //
        //  Shared rather than a plain member: the search's lambdas deliberately
        //  hold no pointer to this page (a background tree must survive the
        //  window closing), so the one thing they share with it is a counted
        //  box instead of `this`.
        int growFoldIndex_ = -1;
        std::shared_ptr<std::atomic<float>> growFoldNow_
            = std::make_shared<std::atomic<float>> (0.0f);

        float growSeedDb_ = 0.0f, growRootDb_ = 0.0f, growBestDb_ = 0.0f;

        //  The winner through the strict ruler, and the offset it needed. Equal
        //  to growBestDb_ when the alignment is off; smaller-than-nothing
        //  evidence that the ruler was doing something when it is on.
        float growBestStrictDb_ = 0.0f;
        int   growBestShift_ = 0;
        float growWorstDb_ = 0.0f;              // the plot's colour scale
        float growMinHeard_ = 0.0f, growMeanHeard_ = 0.0f;   // strand ends, as heard
        std::vector<std::array<float, 2>> growProbeDb_;      // per gene: +1 / -1 step cost

        //  Every box point's score in render order - the evidence for whether a
        //  point scores the same in a 56-point run and in a 300-point one.
        std::vector<float> growBoxScores_;
        int growDone_ = 0, growTotal_ = 0, growRenders_ = 0;
        double growSeconds_ = 0.0;
        int pickedStrand_ = -1, pickedNode_ = -1;
        bool autoGrow_ = false;                 // ERRA_SYNTH_MATCH_GROW: press GROW itself
        bool autoGrew_ = false;                 // ...once, not on every re-measurement

        //  Is the candidate tree showing? Collapsed is how the page opens.
        //
        //  The tree is the second half of the feature and it is the first thing
        //  a new user does not need: open by default it took 30% of the page to
        //  say "press GROW", while the sentence that explains the whole page -
        //  what just got converted and where it went - was one 10px line at the
        //  very bottom. Collapsed, the bands get the full width, the tree is a
        //  single bar that says how many strands it has, and the page answers
        //  the only question a first-time user is asking.
        bool growOpen_ = false;
        juce::Rectangle<int> growR_, growPlotR_;
        juce::TextButton growBtn_ { "GROW" };

        juce::String branch_ { "AWAITING ANALYSIS" };
        bool branchIsTable_ = false;

        //  Where a candidate's oscillator comes from, and what a genome is made
        //  of. One enum rather than two flags: the table and the gene list have
        //  to agree, and two booleans can disagree. Declared near the top with
        //  sourceFromName; the meaning of each value is written there.
        GrowSource growSource_ = GrowSource::sample;

        //  Frames a candidate may slide before it is graded - the alignment
        //  mode, in frames at 50 a second. Zero is the strict ruler the search
        //  was born with. Set from the control port and from
        //  ERRA_SYNTH_MATCH_ALIGN while the four-source comparison runs; the
        //  number that matters is in docs 17.8, and it is not small.
        int growAlign_ = 0;

        //  Cut the recording's lead-in before measuring, so frame 0 means "the
        //  sound starts here" on both sides. Off by default: it was built to
        //  explain the speech source's 24 dB and did not (see docs 17.8.5) -
        //  trimming 3 frames left the distance where it was, which says the slip
        //  is not lead-in silence but the patch's own slower attack. Kept as an
        //  option because it costs nothing and says where the difference is not.
        bool growTrimLead_ = false;
        int  growTrimFrames_ = 0;        // frames actually cut, for the report

        //  Whether the synth genome carries the four LFO genes. On by default;
        //  ERRA_SYNTH_MATCH_LFO=0 drops them, which is the control the 3.27 dB
        //  on saw220 is judged against - four extra dimensions change where the
        //  Halton box lands, so "it got better" is not by itself evidence that
        //  the LFO was used. docs 17.8.3.
        bool growLfo_ = true;

        //  How many points fill the box. Fifty-six was the old default; 300 is
        //  the baseline the numbers are taken at, and 512 measured worse, not
        //  better - a denser box reshuffles the top K and descent follows it
        //  into a worse valley. ERRA_SYNTH_MATCH_BOX overrides.
        int growBox_ = 300;

        //  How many of the box's best points get their own descent. Raising it
        //  cannot make a tree worse, but it saturates - 3 and 5 came out
        //  bit-identical on the 25-gene genome, so 5 only buys 300 renders.
        //  ERRA_SYNTH_MATCH_STARTS overrides.
        int growStarts_ = osgrow::Settings{}.starts;

        //  The drift floor: how much better a step has to be before descent
        //  takes it, in dB. Kept next to the other search knobs because it is
        //  one - ERRA_SYNTH_MATCH_TOL overrides it, 0 restores the old
        //  every-improvement rule.
        float growTolerance_ = osgrow::Settings{}.tolerance;

        //  Which sequence fills the box. ERRA_SYNTH_MATCH_BOXSEQ=kronecker.
        bool growKronecker_ = osgrow::Settings{}.kronecker;

        //  Gene names to keep, empty meaning "all of them". ERRA_SYNTH_MATCH_GENES.
        juce::StringArray growGeneFilter_;

        //  What slot 0 is built from before a GROW starts.
        //  ERRA_SYNTH_MATCH_TABLE = shapes | sample | splice.
        //
        //  `shapes` (default) is the engine's six static waves - what every
        //  number up to docs 18.15 was measured on, so it stays the default: a
        //  default that changes the sound of a measurement invalidates the
        //  record.
        //
        //  `sample` is the recording's own spectrum laid out as one-cycle
        //  frames; it needs a real f0 and misreads abstract material.
        //
        //  `splice` is consecutive windows of the recording with no pitch
        //  detection at all - the only path that can carry a texture that has
        //  no period. See the env block above.
        int growTableMode_ = 0;   // 0 shapes, 1 one cycle, 2 splice

        // ---- the strip in the TABLE card ------------------------------------
        //  Five states, because the two knobs above are one decision when seen
        //  from the page: which table the next GROW builds slot 0 from.
        //
        //      BUILD   growSource_ = sample  - slot 0 keeps the cut BUILD made
        //      SHAPES  shapes + mode 0       - the engine's six static waves
        //      REC     shapes + mode 1       - the recording, one cycle a frame
        //      SPLICE  shapes + mode 2       - the recording, raw grains
        //      SYNTH   synth (mode whatever)- same table, the synth's genome
        //
        //  Why a plan rather than two controls: with source left at `sample`
        //  the mode is dead - startGrow skips installSampleTable entirely on
        //  that branch - so a mode strip that did not also move the source
        //  would light a chip and change nothing. The plan is the pair, so
        //  what is lit is what the next GROW does.
        //
        //  The strip is also the only place the table's *note* is said out
        //  loud. That number is a ceiling, not a setting: a frame holds one
        //  cycle, so nothing under the note can be in the table at all. comb
        //  measured f0 1574 Hz while all its energy was under 88 Hz, and the
        //  grown patch lost 47.9 dB to a note that was two octaves too high.
        int tablePlan() const
        {
            if (growSource_ == GrowSource::sample)
                return 0;

            if (growSource_ == GrowSource::synth)
                return 4;

            return 1 + juce::jlimit (0, 2, growTableMode_);
        }

        static const char* tablePlanName (int plan)
        {
            switch (plan)
            {
                case 0:  return "BUILD";
                case 1:  return "SHAPES";
                case 2:  return "REC";
                case 3:  return "SPLICE";
                default: return "SYNTH";
            }
        }

        //  The note the table will actually be played at, in Hz.
        //
        //  Three cases, and they have to match startGrow/buildPreset or the
        //  number on the card is a promise the patch does not keep:
        //
        //  - an edited f0 is what BUILD cuts at and what GROW keeps, so it wins;
        //  - the `sample` plan keeps whatever table BUILD cut, so its note is
        //    BUILD's note, which is tablePlayF0();
        //  - REC and SPLICE cut the table themselves at tablePlayF0();
        //  - SHAPES installs the engine's six waves, which have no cut at all,
        //    so it plays at the analysed f0 the way the page always did.
        double previewNoteHz() const
        {
            if (f0Edited_ && f0_ > 0.0)
                return f0_;

            if (growSource_ == GrowSource::sample || growTableMode_ != 0)
                return tablePlayF0();

            return f0_;
        }

        //  One press. Sets both knobs, says what changed in the foot line, and
        //  leaves the grown tree alone: the tree on screen was measured with
        //  the plan it was grown under, and clearing it would throw away the
        //  only record of that.
        void setTablePlan (int plan)
        {
            plan = juce::jlimit (0, 4, plan);

            const int before = tablePlan();

            if (plan == before)
                return;

            switch (plan)
            {
                case 0:
                    growSource_ = GrowSource::sample;
                    break;

                //  Coming from BUILD there is no mode to keep - that branch
                //  always grew on BUILD's own cut - so SYNTH starts from the
                //  engine's shapes rather than from whatever mode was left in
                //  the member by a run that no longer applies.
                case 4:
                    growSource_ = GrowSource::synth;

                    if (before == 0)
                        growTableMode_ = 0;
                    break;

                default:
                    growSource_    = GrowSource::shapes;
                    growTableMode_ = plan - 1;
                    break;
            }

            const double hz = previewNoteHz();

            //  The note only means something once there is a recording to take
            //  it from; before that tablePlayF0() answers 40 Hz for a band set
            //  of -60s, and a number with nothing behind it is worse than none.
            //
            //  fromUTF8 for the middle dot, not juce::String(const char*): that
            //  constructor reads ASCII and renders U+00B7 as "Â·" - the mistake
            //  this page has already made once (see the GROW title).
            status_ = juce::String ("grow from ") + juce::String (tablePlanName (plan)).toLowerCase()
                    + (analysed_ && hz > 0.0
                         ? juce::String::fromUTF8 ("  \xc2\xb7  note ")
                               + juce::String (juce::roundToInt (hz)) + " Hz"
                         : juce::String());

            repaint (tableR_);
            repaint (footR_); repaint (statusR_);
        }

        //  The same five states by name, for the environment and the control
        //  port. Returns -1 for anything it does not recognise rather than
        //  guessing.
        //
        //  `sample` means REC and not BUILD, because that is what the name has
        //  meant since docs 18.16: the recording re-cut at the plan's note,
        //  one cycle per frame. BUILD's own cut is `build`, which is what the
        //  page does when nobody has said anything.
        static int tablePlanFromName (const juce::String& name)
        {
            const auto n = name.trim().toLowerCase();

            if (n.startsWith ("splice") || n.startsWith ("grain")
                || n.startsWith ("abstract") || n.startsWith ("texture"))
                return 3;

            if (n.startsWith ("build") || n.startsWith ("cut") || n.startsWith ("asmade"))
                return 0;

            if (n.startsWith ("shape"))
                return 1;

            if (n.startsWith ("synth"))
                return 4;

            if (n.startsWith ("sample") || n.startsWith ("rec") || n.startsWith ("cycle"))
                return 2;

            return -1;
        }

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
            //  playF0_ is set for a recording table and overrides the analysed
            //  pitch. A table frame is ONE cycle, so a frame cannot hold a
            //  component below its own fundamental: play a 1574 Hz note and the
            //  whole region under 1574 Hz is unavailable, no matter what the
            //  search does. The analysed f0 is a fine note when the recording is
            //  pitched; it is not a note at all when it is the spacing of a comb
            //  filter or the period of noise. See tablePlayF0().
            const double f = playF0_ > 0.0 ? playF0_ : f0_;

            if (f <= 0.0)
                return 60;

            return juce::jlimit (12, 108,
                                 (int) std::lround (69.0 + 12.0 * std::log2 (f / 440.0)));
        }

        //  The note a recording table is played at. It also decides the table's
        //  frame length (installSampleTable pins window = sampleRate / f), which
        //  is what makes the two numbers impossible to disagree.
        //
        //  Auto: three rules, in order.
        //
        //  1. No period at all (L0, the sampler branch): the analysed f0 is the
        //     spacing of a noise grain, not a note. A shorter window of the same
        //     noise carries less, so these use the band-derived floor.
        //  2. f0 at or below that floor: nothing is being given up. Keep it.
        //  3. f0 above the floor: keep it only if f0's own band carries energy
        //     within 10 dB of the loudest band - the signature of a real note
        //     sitting where the sound is. Otherwise the period detector locked
        //     onto something other than the note, and the frame has to be longer
        //     than f0, so the floor wins.
        //
        //  Measured on the three references (targetDb via `sample info`):
        //
        //    pluck16  f0 220   B3 -1.8 = loudest          -> 220  (B2 floor 88)
        //    comb     f0 1574  B5 -17.5 vs loudest -1.1   -> 40   (16.4 dB off)
        //    spark    f0 899   L0, no period             -> 194  (B3 floor)
        //
        //  Rule 3 is the reason a build stops coming out with -122 dB across
        //  B1-B4: comb used to be cut at 1574 Hz, so a frame held one 1574 Hz
        //  cycle and every band under it had nothing to play.
        double tablePlayF0() const
        {
            if (forcedTableF0_ > 0.0)
                return forcedTableF0_;

            constexpr double kLo = 40.0;
            constexpr double kRatio = 22050.0 / 40.0;

            float loudest = -200.0f;

            for (float v : bandTarget_)
                loudest = juce::jmax (loudest, v);

            int lo = 0;

            for (int i = 0; i < (int) bandTarget_.size(); ++i)
                if (bandTarget_[(size_t) i] > loudest - 20.0f)
                {
                    lo = i;
                    break;
                }

            const double loEdge = kLo * std::pow (kRatio, lo / 8.0);

            if (f0_ <= 0.0)
                return juce::jlimit (25.0, 2000.0, loEdge);

            //  1. nothing periodic to speak of
            if (! branchIsTable_)
                return juce::jlimit (25.0, 2000.0, loEdge);

            //  2. already low enough that no band is being starved
            if (f0_ <= loEdge)
                return juce::jlimit (25.0, 2000.0, f0_);

            //  3. above the floor: is f0 where the sound is?
            int band = 0;

            while (band < 7 && f0_ >= kLo * std::pow (kRatio, (band + 1) / 8.0))
                ++band;

            if (bandTarget_[(size_t) band] > loudest - 10.0f)
                return juce::jlimit (25.0, 2000.0, f0_);

            return juce::jlimit (25.0, 2000.0, loEdge);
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
            //  A new file is a new conversion: autoSaved_ arms the next quick
            //  save, and playF0_ is BUILD's decision to make again rather than
            //  the previous recording's note leaking into the one just dropped.
            autoSaved_ = false;
            playF0_    = 0.0;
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

            if (srcLo_.empty())
            {
                //  A drop target has to look like one before the pointer is
                //  over it. A dashed outline says "something goes here" without
                //  a word, which is the only way an empty plot can, and the two
                //  lines under it are the whole of this feature's instructions:
                //  what to do, and what happens if you would rather click.
                auto box = rf.reduced (10.0f);

                juce::Path outline;
                outline.addRoundedRectangle (box, 6.0f);

                juce::Path dashed;
                const float dashes[] { 5.0f, 4.0f };
                juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);

                g.setColour (kAccentOsc.base.withAlpha (dragHot_ ? 0.85f : 0.30f));
                g.fillPath (dashed);

                //  The pair is centred as a pair: stacked around the middle of
                //  the box, 34 apart, rather than hung off its top and bottom
                //  edges - which read as two unrelated captions in a 300 px
                //  tall box.
                g.setFont (labelFont (metrics::kFontEmphasis));
                g.setColour (kOffText.withAlpha (dragHot_ ? 0.98f : 0.55f));
                g.drawText (dragHot_ ? "DROP IT" : "DROP A WAV",
                            box.withSizeKeepingCentre (box.getWidth(), 28.0f)
                               .translated (0.0f, -17.0f),
                            juce::Justification::centred, false);

                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (kOffText.withAlpha (dragHot_ ? 0.78f : 0.38f));
                g.drawText ("or press OPEN WAV",
                            box.withSizeKeepingCentre (box.getWidth(), 18.0f)
                               .translated (0.0f, 13.0f),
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

        // ---- the TABLE card's plan strip -------------------------------------
        //  Where the strip sits, derived from tableR_ rather than cached from a
        //  paint pass: a hit test that only starts working after the first
        //  repaint is a hit test that misses the first click - the same rule
        //  the AI page's chips are laid out under.
        //
        //  It sits in the TABLE card because that is the card whose contents
        //  the choice decides: the stack above it is the frames the plan would
        //  produce, and after a GROW it is the frames it did produce.
        juce::Rectangle<int> tablePaletteStrip() const
        {
            //  The strip is GROW's source picker, so it only exists while GROW
            //  is open. A control for a panel that is not showing is a control
            //  whose effect nobody can see.
            if (tableR_.isEmpty() || ! growOpen_)
                return {};

            auto r = tableR_.reduced (10, 8);
            r.removeFromTop (kHeaderH + 4);

            if (r.getHeight() < kPaletteH + 8)
                return {};

            return r.removeFromBottom (kPaletteH);
        }

        std::array<juce::Rectangle<int>, 5> tablePaletteRects() const
        {
            std::array<juce::Rectangle<int>, 5> out {};

            const auto strip = tablePaletteStrip();

            if (strip.isEmpty())
                return out;

            const auto font = labelFont (metrics::kFontCaption);
            constexpr int kPadX = 8, kChipGap = 3;

            //  Widths from the font, not from a guess: this is the only row on
            //  the page where five labels and a number share one line, and at
            //  10 px "SPLICE" and "SHAPES" are close enough that a fixed width
            //  would clip one of them on some skins.
            const int captionW = (int) std::ceil (font.getStringWidthFloat ("GROW FROM")) + 10;
            int x = strip.getX() + captionW;

            for (int i = 0; i < 5; ++i)
            {
                const int w = (int) std::ceil (font.getStringWidthFloat (tablePlanName (i)))
                            + 2 * kPadX;

                out[(size_t) i] = { x, strip.getY(), w, strip.getHeight() };
                x += w + kChipGap;
            }

            return out;
        }

        int tablePaletteHit (juce::Point<int> p) const
        {
            const auto rects = tablePaletteRects();

            for (int i = 0; i < 5; ++i)
                if (rects[(size_t) i].contains (p))
                    return i;

            return -1;
        }

        void paintTablePalette (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            const auto rects = tablePaletteRects();

            if (area.isEmpty() || rects[0].getWidth() <= 0)
                return;

            //  Nothing loaded, nothing to grow from: the strip stays legible
            //  but quiet, the way the rest of the page treats an empty state -
            //  visible enough to say the choice exists, faint enough not to
            //  claim it applies to anything yet.
            const bool ready = analysed_;
            const int current = tablePlan();
            const auto tint = kAccentOsc.base;

            g.setFont (labelFont (metrics::kFontCaption));
            g.setColour (kOffText.withAlpha (ready ? 0.72f : 0.32f));
            g.drawText ("GROW FROM",
                        area.withWidth (juce::jmax (0, rects[0].getX() - area.getX() - 10)),
                        juce::Justification::centredLeft, false);

            for (int i = 0; i < 5; ++i)
            {
                const auto chip = rects[(size_t) i].toFloat();
                const bool on = i == current;

                g.setColour (on ? tint.withAlpha (ready ? 0.20f : 0.09f)
                                : kPlotBg.withAlpha (ready ? 0.75f : 0.35f));
                g.fillRoundedRectangle (chip, 4.0f);

                g.setColour (on ? tint.withAlpha (ready ? 0.85f : 0.32f)
                                : kBorder.withAlpha (ready ? 0.40f : 0.18f));
                g.drawRoundedRectangle (chip.reduced (0.5f), 4.0f, 1.0f);

                g.setColour (on ? tint.withAlpha (ready ? 0.95f : 0.40f)
                                : kOffText.withAlpha (ready ? 0.70f : 0.30f));
                g.drawText (tablePlanName (i), rects[(size_t) i],
                            juce::Justification::centred, false);
            }

            //  The note, after the last chip. It belongs to the recording
            //  rather than to any one chip, but it only exists because the
            //  recording palettes read it: on BUILD and SHAPES the patch simply
            //  plays at the analysed f0, which the READOUT already says.
            auto tail = area.withLeft (rects[4].getRight() + 12);

            if (tail.getWidth() < 40)
                return;

            const double hz = previewNoteHz();

            g.setColour (kOffText.withAlpha (ready && hz > 0.0 ? 0.80f : 0.30f));
            g.drawText (ready && hz > 0.0 ? "note " + juce::String (juce::roundToInt (hz)) + " Hz"
                                          : juce::String ("note --"),
                        tail, juce::Justification::centredLeft, true);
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
            //
            //  A tag, not a button. It was a filled rounded rectangle across the
            //  card, which is the shape of every pressable thing on this page -
            //  and nothing happens when it is pressed, because it is the
            //  sentence that explains the analysis rather than a control.
            auto pill = r.removeFromBottom (26).reduced (0, 3);
            if (pill.getHeight() <= 0)
                return;

            const auto tint = branchIsTable_ ? kAccentEngine.base : kAccentOsc.base;

            g.setColour (tint.withAlpha (analysed_ ? 0.85f : 0.28f));
            g.fillRoundedRectangle (pill.removeFromLeft (3).reduced (0, 2).toFloat(), 1.5f);

            pill.removeFromLeft (7);
            g.setFont (labelFont (metrics::kFontCaption));
            g.setColour (tint.withAlpha (analysed_ ? 0.95f : 0.45f));
            g.drawText (branch_, pill, juce::Justification::centredLeft, false);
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
        //
        //  Every message this page writes already existed. They all landed in a
        //  16 px strip along the bottom edge, which is where a status line goes
        //  when the page is a tool for its author - and the sentence that says
        //  "converted 2000 ms of audio -> "pluck16", saved and now playing" is
        //  not a log line, it is the product. So it sits at the top of the
        //  action column, at the emphasis size, coloured by what it says.
        enum class Mood { idle, busy, ok, warn, bad };

        //  Derived from the message rather than set beside each of the thirty
        //  writes: a mood that has to be remembered at thirty call sites is a
        //  mood that is wrong on the thirty-first. The prefixes below are this
        //  page's own vocabulary (see every `status_ =` below); anything that
        //  matches none of them reads as ordinary information, which is the
        //  safe default for a message whose tone nobody classified.
        static Mood moodOf (const juce::String& s)
        {
            if (s.isEmpty())
                return Mood::idle;

            const auto l = s.toLowerCase();

            if (l.startsWith ("measuring") || l.startsWith ("growing") || l.startsWith ("building"))
                return Mood::busy;

            if (l.startsWith ("converted") || l.startsWith ("saved") || l.startsWith ("built")
                 || l.startsWith ("grew") || l.startsWith ("hearing") || l.startsWith ("loaded as"))
                return Mood::ok;

            for (const char* phrase : { "cannot", "could not", "no wavetable", "came out empty",
                                        "failed", "is gone", "refused", "not readable" })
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

            r.removeFromLeft (10);
            r.removeFromLeft (4);

            g.setFont (labelFont (metrics::kFontEmphasis));
            g.setColour ((idle ? kOffText : kBodyText).withAlpha (idle ? 0.72f : 0.96f));

            //  The idle text is the whole instruction for the whole feature, so
            //  it is written out rather than left to the button label: "OPEN WAV"
            //  says how to open one, not that opening one is all there is to it.
            g.drawFittedText (status_.isNotEmpty()
                                ? status_
                                : juce::String ("Drop a wav anywhere on this page - it becomes "
                                                "a preset and starts playing."),
                              r, juce::Justification::topLeft, 5, 1.0f);
        }

        // ---- the tree, folded ------------------------------------------------
        //  Where the fold lives: the far right of the tree's header when it is
        //  open, the far right of the bar when it is shut. Derived from the two
        //  rectangles rather than cached, so a hit test cannot lag a relayout.
        juce::Rectangle<int> growFoldRect() const
        {
            if (growOpen_)
            {
                if (growR_.isEmpty())
                    return {};

                auto head = growR_.reduced (10, 8).removeFromTop (kHeaderH);
                return head.removeFromRight (18).expanded (2, 2);
            }

            if (growBarR_.isEmpty())
                return {};

            return growBarR_.reduced (10, 0).removeFromRight (18).expanded (2, 0);
        }

        void paintFold (juce::Graphics& g, juce::Rectangle<int> r, bool open) const
        {
            if (r.isEmpty())
                return;

            //  A triangle rather than a glyph: the two chevrons live in every
            //  system font at a different weight, size and baseline, and this is
            //  two triangles either way.
            const auto c = r.toFloat().getCentre();
            juce::Path p;

            if (open)
                p.addTriangle (c.x - 4.0f, c.y - 2.0f, c.x + 4.0f, c.y - 2.0f, c.x, c.y + 2.5f);
            else
                p.addTriangle (c.x - 2.0f, c.y - 4.0f, c.x - 2.0f, c.y + 4.0f, c.x + 2.5f, c.y);

            g.setColour (kOffText.withAlpha (growBarHot_ ? 0.98f : 0.72f));
            g.fillPath (p);
        }

        //  One line that says the tree exists, what it last grew, and that it
        //  opens. The whole bar is the target, so finding it costs one click
        //  anywhere on the line rather than one click on an 18 px chevron.
        void paintGrowBar (juce::Graphics& g, juce::Rectangle<int> r) const
        {
            if (r.isEmpty())
                return;

            const auto rf = r.toFloat();
            g.setColour (kCardBg);
            g.fillRoundedRectangle (rf, 6.0f);
            g.setColour (kBorder.withAlpha (growBarHot_ ? 0.85f : 0.5f));
            g.drawRoundedRectangle (rf.reduced (0.5f), 6.0f, 1.0f);

            auto inner = r.reduced (10, 0);

            g.setFont (labelFont (metrics::kFontCaption));
            const int nameW = (int) std::ceil (g.getCurrentFont().getStringWidthFloat ("GROW")) + 12;
            g.setColour (kOffText.withAlpha (growBarHot_ ? 0.95f : 0.8f));
            g.drawText ("GROW", inner.removeFromLeft (nameW),
                        juce::Justification::centredLeft, false);

            juce::String note;

            if (growState_ == GrowState::running)
                note = "growing " + juce::String (growDone_) + "/" + juce::String (growTotal_);
            else if (growState_ == GrowState::done && ! strandsUi_.empty())
                note = juce::String ((int) strandsUi_.size())
                     + (strandsUi_.size() == 1 ? " strand  ·  best " : " strands  ·  best ")
                     + juce::String (growBestDb_, 1) + " dB";
            else
                note = "searches around this patch for a closer one";

            inner.removeFromRight (18);
            g.setColour (kOffText.withAlpha (0.5f));
            g.drawText (note, inner, juce::Justification::centredLeft, true);

            paintFold (g, growFoldRect(), false);
        }

        void paintFoot (juce::Graphics& g, juce::Rectangle<int> area) const
        {
            if (area.isEmpty())
                return;

            g.setFont (labelFont (metrics::kFontCaption));

            //  Not the status sentence again: that now lives in the CONVERT
            //  card, and printing it twice on one page makes the small one look
            //  like the log of the big one. This row carries what a screenshot
            //  or a bug report needs to identify the run - which file, from
            //  where - and it keeps the sentence only when the card has no room
            //  for it, which happens on a window shorter than the layout wants.
            juce::String left;

            if (statusR_.isEmpty())
                left = status_;
            else if (filePath_.isNotEmpty())
                left = juce::File (filePath_).getParentDirectory().getFileName()
                     + " / " + juce::File (filePath_).getFileName();

            g.setColour (kOffText.withAlpha (0.55f));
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
