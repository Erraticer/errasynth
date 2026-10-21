#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

#include "ControlWidgets.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "PluginProcessor.h"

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
//  The page owns no analysis of its own, and that is deliberate. f0, the
//  periodicity verdict and the band energies are computed by the Python side
//  (tools/sample2preset) because the C++ descriptor in `analyze` must stay the
//  one true measurement of a *loaded patch*, and a second implementation here
//  would be a second answer to the same question — exactly the "descriptors
//  from two sources never converge" trap. What this page computes is only what
//  is cheap, local and impossible to get wrong: duration, peak, RMS, crest.
//  Everything a decision rides on arrives through setAnalysis() /
//  setRenderedBands() and is shown, not derived.
//
//  The one real interaction it has today is the drop: a wav anywhere on the
//  page is decoded and drawn. That is enough to lay the page out against real
//  material, which is what a first landing needs to be judged on.
// ============================================================================
namespace osui
{
    class MatchPage : public juce::Component,
                      public ostheme::SkinAware,
                      public juce::FileDragAndDropTarget
    {
    public:
        explicit MatchPage (ErraSynthAudioProcessor& p)
            : proc_ (p)
        {
            formats_.registerBasicFormats();

            build_.setEnabled (false);
            save_ .setEnabled (false);
            build_.setTooltip ("Waiting for an analysis.");
            save_ .setTooltip ("Waiting for a build.");

            drop_.onClick = [this] { chooseFile(); };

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
            repaint();
        }

        void setRenderedBands (const std::array<float, 8>& renderedDb)
        {
            bandRendered_ = renderedDb;
            rendered_ = true;
            save_.setEnabled (true);
            repaint (bandsR_);
        }

        void setBranch (const juce::String& text, bool wavetable)
        {
            branch_        = text;
            branchIsTable_ = wavetable;
            repaint (readoutR_);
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

            paintCard (g, bandsR_, rendered_ ? "BANDS  ·  TARGET vs RENDERED" : "BANDS  ·  8-BAND LOG",
                       inner);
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

        juce::TextButton drop_  { "OPEN WAV" };
        juce::TextButton build_ { "BUILD PRESET" };
        juce::TextButton save_  { "SAVE PRESET" };

        juce::Rectangle<int> sourceR_, tableR_, readoutR_, actionsR_, bandsR_, footR_;

        bool dragHot_ = false;

        // What the drop decoded. `srcLo_`/`srcHi_` are per-column min/max over
        // 1024 buckets, not the samples: the picture is the only consumer and a
        // 1024-entry envelope survives any window width without re-reading the
        // file on every resize.
        juce::String fileName_;
        double sr_ = 0.0, durSec_ = 0.0, peakDb_ = 0.0, rmsDb_ = 0.0, crestDb_ = 0.0;
        int channels_ = 0;
        std::vector<float> srcLo_, srcHi_;

        // Filled by setAnalysis() / setRenderedBands(). -60 dB is the floor
        // both rails are drawn against, so "no data" and "silence" look apart:
        // a rail with no data is an empty channel, a silent band is a flat one.
        std::array<float, 8> bandTarget_ {{ -60, -60, -60, -60, -60, -60, -60, -60 }};
        std::array<float, 8> bandRendered_ {{ -60, -60, -60, -60, -60, -60, -60, -60 }};
        double f0_ = 0.0, periodicity_ = 0.0, attackMs_ = 0.0, centroidHz_ = 0.0;
        int frames_ = 0;
        bool analysed_ = false, rendered_ = false;

        juce::String branch_ { "AWAITING ANALYSIS" };
        bool branchIsTable_ = false;

        juce::String patchName_;
        juce::String status_;

        // ---- helpers -------------------------------------------------------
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

        //  Decodes the first 30 s of a file and measures it. A cap rather than
        //  the whole file because this is a preview: the analysis that decides
        //  anything runs in Python against the file itself, so nothing here has
        //  to hold a five-minute take in memory.
        void loadFile (const juce::File& f)
        {
            srcLo_.clear();
            srcHi_.clear();
            analysed_ = false;
            rendered_ = false;
            frames_   = 0;
            branch_   = "AWAITING ANALYSIS";
            build_.setEnabled (false);
            save_ .setEnabled (false);
            bandTarget_.fill (-60.0f);
            bandRendered_.fill (-60.0f);

            std::unique_ptr<juce::AudioFormatReader> reader (formats_.createReaderFor (f));

            if (reader == nullptr || reader->lengthInSamples <= 0)
            {
                status_ = "unreadable: " + f.getFileName();
                fileName_.clear();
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

            const std::array<Row, 5> rows {{
                { "F0",          analysed_ ? juce::String (f0_, 2) + " Hz"           : juce::String ("--") },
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
                g.drawText (row.label, line, juce::Justification::centredLeft, false);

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
