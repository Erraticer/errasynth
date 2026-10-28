#include "TranscribePage.h"

#include "ModDrag.h"     // ERRA_SYNTH_TRACE_DRAG breadcrumbs: a press that does
                         // nothing has to be distinguishable from a press that
                         // never arrived, and a screenshot cannot tell them apart

namespace osui
{
namespace
{

//  AudioFormatManager is not copyable, so the registration cannot be done in a
//  lambda that returns one by value. A subclass that registers in its own
//  constructor is the shortest way to a static that is ready on first use.
struct RegisteredFormats : juce::AudioFormatManager
{
    RegisteredFormats() { registerBasicFormats(); }
};

juce::AudioFormatManager& formats()
{
    //  The same registration the engine does, kept separate on purpose: this
    //  one is only ever touched from the message thread, while the engine's copy
    //  is read from a worker. Sharing it would need a lock around every read and
    //  buys nothing - registering the basic formats is a few dozen bytes.
    static RegisteredFormats manager;
    return manager;
}

//  Header height, in one place: the title, the rule under it, the subtitle.
constexpr int kHeaderH = 24 + 1 + osui::metrics::kGap + 18;

constexpr int kFileRowH   = 24;
constexpr int kSelRowH    = 20;
constexpr int kActionRowH = 30;
constexpr int kStatusRowH = 44;

//  The two exits on the action row. The first is wide because it is the page's
//  namesake; the second only has to hold four words, and the row still has room
//  for the sentence beside them at any width the page is ever given.
constexpr int kTranscribeW = 190;
constexpr int kCutW        = 118;

//  The three rows under the waveform, with their gaps: the selection line, the
//  action row, the status line. One number, because all four functions that
//  used to compute it separately disagreed - see belowStack().
constexpr int kBelowRows = osui::metrics::kGap + kSelRowH
                         + osui::metrics::kGap + kActionRowH
                         + osui::metrics::kGap + kStatusRowH;

const char* const kChooserPattern = "*.wav;*.mp3;*.flac;*.ogg;*.aiff;*.aif;*.m4a";

juce::String noteName (int pitch)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    if (pitch < 0 || pitch > 127)
        return "?";

    return juce::String (names[pitch % 12]) + juce::String (pitch / 12 - 1);
}

//  A kit's keys are named the way the zone table names them, not the way this
//  page names notes.
//
//  Those two are an octave apart on purpose, and the table's is the one a user
//  can check by eye: it asks the on-screen keyboard, which spells MIDI 36 "C1"
//  because its octaveNumForMiddleC is 3 (SampleZoneOverlay.h:2247 records the
//  day the table and the keys disagreed). A result line here saying "C2-A#4"
//  for the same rows would be wrong by an octave two inches below the table it
//  is sending the user to - the exact drift that comment was written about.
juce::String keyName (int key)
{
    return juce::MidiMessage::getMidiNoteName (key, true, true, 3);
}

juce::String minutesSeconds (double seconds)
{
    const int total = (int) std::round (juce::jmax (0.0, seconds));
    return juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2);
}

bool isAudioFile (const juce::File& f)
{
    return f.hasFileExtension ("wav;mp3;flac;ogg;aiff;aif;m4a");
}

} // namespace

// ============================================================================
//  The worker. One inference at a time, on its own thread, reporting back with
//  the finished notes rather than with a live pattern - which is what keeps the
//  roll written exactly once, on the message thread.
// ============================================================================
class TranscribePage::Job : public juce::Thread
{
public:
    Job (TranscribePage& owner, const juce::File& file, const ostr::EngineParams& params)
        : juce::Thread ("transcribe"), owner_ (owner), file_ (file), params_ (params)
    {
    }

    void run() override
    {
        errasynth::NotePattern scratch;
        scratch.clear();

        const ostr::EngineResult result =
            ostr::transcribeInto (file_.getFullPathName().toStdString(), scratch, params_);

        std::vector<errasynth::Note> notes (scratch.notes, scratch.notes + scratch.count);

        if (threadShouldExit())
            return;

        //  SafePointer, not `this`: the page can be destroyed - the plugin
        //  window closed, the tab torn down - while this is still in flight, and
        //  an inference takes long enough for that to be a real window rather
        //  than a theoretical one.
        //
        //  deliver() rather than a direct call because the lambda is not a
        //  member of TranscribePage and finishJob is private. deliver is a
        //  member of Job, which is nested, so it has the access.
        juce::MessageManager::callAsync (
            [safe = juce::Component::SafePointer<TranscribePage> (&owner_), result, notes]
            {
                Job::deliver (safe.getComponent(), result, notes);
            });
    }

    static void deliver (TranscribePage* page, const ostr::EngineResult& result,
                         std::vector<errasynth::Note> notes)
    {
        if (page != nullptr)
            page->finishJob (result, std::move (notes));
    }

private:
    TranscribePage& owner_;
    juce::File file_;
    ostr::EngineParams params_;
};

// ============================================================================

TranscribePage::TranscribePage (ErraSynthAudioProcessor& p)
    : proc_ (p)
{
    choose_.setButtonText ("Choose...");
    dress (choose_, false);
    choose_.onClick = [this] { openChooser(); };
    choose_.setTooltip ("Pick an audio file to transcribe");
    addAndMakeVisible (choose_);

    clear_.setButtonText ("Clear");
    dress (clear_, false);
    clear_.onClick = [this] { clearFile(); };
    clear_.setTooltip ("Unload this file and go back to the drop area");
    addAndMakeVisible (clear_);

    transcribe_.setButtonText ("Transcribe to roll");
    dress (transcribe_, true);
    transcribe_.onClick = [this] { beginTranscribe(); };
    transcribe_.setTooltip ("Replace the piano roll with the notes in the selection");
    addAndMakeVisible (transcribe_);

    //  The second exit. Deliberately not a second primary button: two filled
    //  buttons on one row read as "pick one of these" with no cue about which is
    //  the page's own job, and the roll is what the page is named after.
    cut_.setButtonText ("Cut to kit");
    dress (cut_, false);
    cut_.onClick = [this] { beginCut(); };
    cut_.setTooltip ("Cut the selection into one key per hit and load it on SAMPLE");
    addAndMakeVisible (cut_);

    resized();
}

TranscribePage::~TranscribePage()
{
    stopAudition();

    if (job_ != nullptr)
    {
        job_->signalThreadShouldExit();
        job_->stopThread (3000);
    }
}

// ---- the editor's timer ----------------------------------------------------

void TranscribePage::syncFromEngine()
{
    //  Nothing to poll: the job reports through callAsync and the file is read
    //  on this thread. The running animation is driven by this page's own timer,
    //  which only exists while a job does.
}

void TranscribePage::timerCallback()
{
    if (state_ == State::running)
        repaint (statusRow());

    if (auditioning_)
    {
        //  The player reports -1 once the segment has run out, which is the only
        //  end-of-audition signal there is. Until then the playhead moves, and
        //  that movement is the feedback that says the press was heard.
        if (proc_.samplePreviewPhase() < 0.0f)
        {
            auditioning_ = false;

            if (state_ != State::running)
                stopTimer();

            repaint();
        }
        else
        {
            repaint (waveArea());
        }

        return;
    }

    if (state_ != State::running)
        stopTimer();
}

// ---- layout ----------------------------------------------------------------

juce::Rectangle<int> TranscribePage::content() const
{
    return getLocalBounds().reduced (osui::metrics::kGapSection);
}

juce::Rectangle<int> TranscribePage::headerRow() const
{
    return content().removeFromTop (24);
}

juce::Rectangle<int> TranscribePage::dropArea() const
{
    auto r = content();
    r.removeFromTop (kHeaderH);

    const int w = juce::jmin (640, r.getWidth());
    const int h = juce::jmin (170, juce::jmax (110, r.getHeight() - 40));

    return juce::Rectangle<int> (r.getX() + (r.getWidth() - w) / 2,
                                 r.getY() + juce::jmax (0, (r.getHeight() - h) / 2),
                                 w, h);
}

juce::Rectangle<int> TranscribePage::fileRow() const
{
    auto r = content();
    r.removeFromTop (kHeaderH);
    return r.removeFromTop (kFileRowH);
}

juce::Rectangle<int> TranscribePage::waveArea() const
{
    auto r = content();
    r.removeFromTop (kHeaderH + kFileRowH + osui::metrics::kGap);

    //  The waveform is the one block that grows with the window: everything
    //  below it is a fixed row, so the picture takes what is left. A file that
    //  is 4 minutes long needs the width more than it needs the height.
    return r.removeFromTop (juce::jmax (60, r.getHeight() - kBelowRows));
}

//  Everything below the waveform: the selection line, the action row, the
//  status line. One rect, and the three rows are cut out of it - each one
//  deriving from the *whole* stack rather than from the row above it.
//
//  That is not fussiness. Deriving from the row above is what broke this
//  layout: actionRow() used to start from selectionRow(), which is only
//  kSelRowH tall, so `removeFromTop (kSelRowH + gap)` ate its own height and
//  returned a zero-height rect. The button still drew - withSizeKeepingCentre
//  gives a child a size regardless - but the status row inherited the same
//  emptiness, which is why the "Analysing", the note count and the error text
//  never appeared. The page ran the transcription and looked identical.
juce::Rectangle<int> TranscribePage::belowStack() const
{
    auto r = content();
    r.removeFromTop (kHeaderH + kFileRowH + osui::metrics::kGap);
    r.removeFromTop (juce::jmax (60, r.getHeight() - kBelowRows));
    return r;
}

juce::Rectangle<int> TranscribePage::selectionRow() const
{
    return belowStack().withTrimmedTop (osui::metrics::kGap)
                       .removeFromTop (kSelRowH);
}

juce::Rectangle<int> TranscribePage::actionRow() const
{
    return belowStack().withTrimmedTop (osui::metrics::kGap + kSelRowH + osui::metrics::kGap)
                       .removeFromTop (kActionRowH);
}

juce::Rectangle<int> TranscribePage::statusRow() const
{
    //  What is left of the stack: the row that carries the progress, the result
    //  and the error, so it is the one that must never come out empty.
    return belowStack().withTrimmedTop (osui::metrics::kGap + kSelRowH
                                      + osui::metrics::kGap + kActionRowH
                                      + osui::metrics::kGap);
}


void TranscribePage::resized()
{
    osui::moddrag::trace ("transcribe resize h " + juce::String (getHeight())
                          + "  wave " + waveArea().toString()
                          + "  sel " + selectionRow().toString()
                          + "  action " + actionRow().toString());

    const bool haveFile = state_ != State::empty;

    choose_.setVisible (haveFile);
    clear_.setVisible (haveFile && state_ != State::running);
    transcribe_.setVisible (haveFile);

    //  A cut publishes the zone table, so it cannot be started while a
    //  transcription is in flight - that one reports back into this page's
    //  status row, and two jobs writing one sentence is how the first result
    //  gets read as the second. Disabled rather than hidden: a button that
    //  vanishes and returns makes the row jump under the pointer.
    cut_.setVisible (haveFile);
    cut_.setEnabled (state_ != State::running);

    if (! haveFile)
        return;

    auto fr = fileRow();

    clear_.setBounds (fr.removeFromRight (58).withSizeKeepingCentre (58, 22));
    fr.removeFromRight (osui::metrics::kGap);
    choose_.setBounds (fr.removeFromRight (86).withSizeKeepingCentre (86, 22));

    transcribe_.setBounds (actionRow().removeFromLeft (kTranscribeW)
                                       .withSizeKeepingCentre (kTranscribeW, 28));

    auto ar = actionRow();
    ar.removeFromLeft (kTranscribeW + osui::metrics::kGap);
    cut_.setBounds (ar.removeFromLeft (kCutW).withSizeKeepingCentre (kCutW, 28));
}

// ---- geometry --------------------------------------------------------------

double TranscribePage::currentBpm() const
{
    const double host = proc_.uiBpm();
    return host > 1.0 ? host : juce::jmax (20.0, proc_.internalBpm());
}

double TranscribePage::barsSeconds() const
{
    //  kMaxTicks over 96 ticks to the quarter: 1920/bpm seconds, 16.0 at 120.
    //  Follows the constant rather than hard-coding, so the roll growing from
    //  two bars to eight widened the default selection with it (4.0 -> 16.0 s).
    //  Anything past this would be transcribed and then refused by the roll.
    const double ppq = (double) (errasynth::NotePattern::kStepsPerBeat
                                 * errasynth::NotePattern::kTicksPerStep);
    return (double) errasynth::NotePattern::kMaxTicks * 60.0 / (currentBpm() * ppq);
}

double TranscribePage::maxSelectionSeconds() const
{
    return juce::jmax (kMinSelection, juce::jmin (seconds_, barsSeconds()));
}

double TranscribePage::xToSeconds (float x) const
{
    auto r = waveArea().toFloat();

    if (r.getWidth() <= 0.0f)
        return 0.0;

    return juce::jlimit (0.0, seconds_, (double) ((x - r.getX()) / r.getWidth()) * seconds_);
}

float TranscribePage::secondsToX (double s) const
{
    auto r = waveArea().toFloat();

    if (seconds_ <= 0.0)
        return r.getX();

    return r.getX() + (float) (s / seconds_) * r.getWidth();
}

bool TranscribePage::overWave (juce::Point<float> p) const
{
    return state_ != State::empty && waveArea().toFloat().contains (p);
}

void TranscribePage::clampSelection()
{
    selStart_ = juce::jlimit (0.0, seconds_, selStart_);
    selEnd_   = juce::jlimit (0.0, seconds_, selEnd_);

    if (selEnd_ < selStart_)
        std::swap (selStart_, selEnd_);

    const double limit = maxSelectionSeconds();

    //  The roll only holds kMaxTicks, so a longer selection would be
    //  transcribed and then half thrown away. Clamping during the drag says so
    //  at the moment the user is deciding, which is better than a warning after
    //  the fact.
    if (selEnd_ - selStart_ > limit)
    {
        if (grab_ == Grab::leftEdge)
            selStart_ = selEnd_ - limit;
        else
            selEnd_ = selStart_ + limit;
    }

    if (selEnd_ - selStart_ < kMinSelection)
    {
        if (grab_ == Grab::leftEdge)
            selStart_ = juce::jmax (0.0, selEnd_ - kMinSelection);
        else
            selEnd_ = juce::jmin (seconds_, selStart_ + kMinSelection);
    }

    selStart_ = juce::jlimit (0.0, juce::jmax (0.0, seconds_ - kMinSelection), selStart_);
    selEnd_   = juce::jlimit (kMinSelection, seconds_, selEnd_);
}

void TranscribePage::resetSelection()
{
    selStart_ = 0.0;
    selEnd_   = juce::jmin (seconds_, maxSelectionSeconds());
    clampSelection();
}

// ---- file ------------------------------------------------------------------

void TranscribePage::openChooser()
{
    chooser_ = std::make_unique<juce::FileChooser> (
        "Choose audio to transcribe",
        juce::File::getSpecialLocation (juce::File::userMusicDirectory),
        kChooserPattern);

    chooser_->launchAsync (juce::FileBrowserComponent::openMode
                           | juce::FileBrowserComponent::canSelectFiles,
                           [safe = juce::Component::SafePointer<TranscribePage> (this)]
                           (const juce::FileChooser& fc)
                           {
                               if (safe == nullptr)
                                   return;

                               const auto file = fc.getResult();

                               if (file.existsAsFile())
                                   safe->loadFile (file);
                           });
}

bool TranscribePage::loadFile (const juce::File& f)
{
    stopAudition();
    clearFile();

    std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (f));

    if (reader == nullptr)
    {
        //  There is no file loaded after this, so the page goes back to the drop
        //  area rather than showing an empty waveform with an error over it.
        state_ = State::empty;
        message_ = "No decoder for " + f.getFileName();
        resized();
        repaint();
        return false;
    }

    const double sr = reader->sampleRate > 0.0 ? reader->sampleRate : 44100.0;
    const juce::int64 total = reader->lengthInSamples;

    if (total <= 1)
    {
        state_ = State::empty;
        message_ = "This file has no audio in it.";
        resized();
        repaint();
        return false;
    }

    const int channels = juce::jmax (1, (int) reader->numChannels);

    //  Read in blocks and mix down as we go, rather than allocating the whole
    //  file as float and then a second copy for the mono sum. A three-minute
    //  stereo track is 64 MB that way and 32 MB this way.
    constexpr int kBlock = 1 << 16;

    juce::AudioBuffer<float> block (channels, kBlock);

    pcm_.assign ((size_t) total, 0.0f);

    juce::int64 pos = 0;
    bool readOk = true;

    while (pos < total && readOk)
    {
        const int n = (int) juce::jmin ((juce::int64) kBlock, total - pos);

        if (! reader->read (&block, 0, n, pos, true, true))
        {
            readOk = false;
            break;
        }

        for (int ch = 0; ch < channels; ++ch)
        {
            const float* src = block.getReadPointer (ch);
            float* dst = pcm_.data() + pos;

            for (int i = 0; i < n; ++i)
                dst[i] += src[i];
        }

        pos += n;
    }

    if (! readOk)
    {
        pcm_.clear();
        state_ = State::empty;
        message_ = "Could not read " + f.getFileName();
        resized();
        repaint();
        return false;
    }

    if (channels > 1)
    {
        const float gain = 1.0f / (float) channels;

        for (float& v : pcm_)
            v *= gain;
    }

    file_    = f;
    rate_    = sr;
    seconds_ = (double) total / sr;

    buildPeaks();
    resetSelection();

    state_ = State::loaded;
    message_.clear();
    notesPlaced_ = 0;
    notesDropped_ = 0;
    rangeText_.clear();
    elapsedMs_ = 0.0;
    kind_ = Kind::roll;
    kitPieces_ = kitFirstKey_ = kitLastKey_ = kitDropped_ = kitReplaced_ = 0;
    kitMs_ = 0.0;
    kitDetail_.clear();

    resized();
    repaint();
    return true;
}

void TranscribePage::clearFile()
{
    stopAudition();

    file_ = juce::File();
    pcm_.clear();
    std::vector<float>().swap (pcm_);
    peaksLo_.clear();
    peaksHi_.clear();
    rate_ = 44100.0;
    seconds_ = 0.0;
    selStart_ = selEnd_ = 0.0;
    state_ = State::empty;
    message_.clear();
    notesPlaced_ = notesDropped_ = 0;
    rangeText_.clear();
    elapsedMs_ = 0.0;
    kind_ = Kind::roll;
    kitPieces_ = kitFirstKey_ = kitLastKey_ = kitDropped_ = kitReplaced_ = 0;
    kitMs_ = 0.0;
    kitDetail_.clear();

    resized();
    repaint();
}

void TranscribePage::buildPeaks()
{
    peaksLo_.assign (kPeaks, 0.0f);
    peaksHi_.assign (kPeaks, 0.0f);

    const int n = (int) pcm_.size();

    if (n < 2)
        return;

    for (int b = 0; b < kPeaks; ++b)
    {
        const int from = (int) ((juce::int64) b * n / kPeaks);
        const int to   = (int) ((juce::int64) (b + 1) * n / kPeaks);
        const int last = juce::jmin (n, juce::jmax (from + 1, to));

        float lo = 0.0f;
        float hi = 0.0f;

        for (int i = from; i < last; ++i)
        {
            lo = juce::jmin (lo, pcm_[(size_t) i]);
            hi = juce::jmax (hi, pcm_[(size_t) i]);
        }

        peaksLo_[(size_t) b] = lo;
        peaksHi_[(size_t) b] = hi;
    }
}

// ---- audition --------------------------------------------------------------

void TranscribePage::startAudition()
{
    if (pcm_.empty() || rate_ <= 0.0)
        return;

    const int from = juce::jlimit (0, (int) pcm_.size() - 1, (int) (selStart_ * rate_));
    const int to   = juce::jlimit (from + 2, (int) pcm_.size(), (int) std::ceil (selEnd_ * rate_));

    if (to - from < 2)
        return;

    proc_.previewTranscribeSegment (pcm_.data() + from, to - from, rate_);
    auditioning_ = true;

    osui::moddrag::trace ("transcribe audition " + juce::String (from) + ".." + juce::String (to)
                          + " of " + juce::String ((int) pcm_.size())
                          + " at " + juce::String (rate_, 0));

    //  A press with no visible answer reads as a dead page even when the audio
    //  is playing, so the press starts the timer that walks the playhead across
    //  the selection and the hint under it changes to "playing the selection".
    //  The timer was only ever started for a running job before this, which is
    //  why holding the selection looked like nothing happened.
    repaint();
    startTimerHz (30);
}

void TranscribePage::stopAudition()
{
    if (! auditioning_)
        return;

    osui::moddrag::trace ("transcribe audition stop");

    proc_.stopTranscribeSegmentPreview();
    auditioning_ = false;

    if (state_ != State::running)
        stopTimer();

    repaint();
}

// ---- transcription ---------------------------------------------------------

void TranscribePage::beginTranscribe()
{
    osui::moddrag::trace ("transcribe begin  state " + juce::String ((int) state_)
                          + "  file " + file_.getFileName()
                          + "  sel " + juce::String (selStart_, 2) + "-" + juce::String (selEnd_, 2));

    if (state_ == State::running || ! file_.existsAsFile())
        return;

    stopAudition();

    ostr::EngineParams params;
    params.bpm              = currentBpm();
    params.startSeconds     = selStart_;
    params.maxSourceSeconds = juce::jmax (kMinSelection, selEnd_ - selStart_);
    params.mergeHarmonics   = true;

    state_ = State::running;
    message_.clear();
    jobStartedAt_ = juce::Time::getMillisecondCounterHiRes();

    if (job_ != nullptr)
    {
        job_->signalThreadShouldExit();
        job_->stopThread (2000);
        job_.reset();
    }

    startTimerHz (20);
    resized();
    repaint();

    job_ = std::make_unique<Job> (*this, file_, params);
    job_->startThread();
}

void TranscribePage::finishJob (const ostr::EngineResult& result,
                                std::vector<errasynth::Note> notes)
{
    stopTimer();

    if (job_ != nullptr)
    {
        job_->signalThreadShouldExit();
        job_->stopThread (2000);
        job_.reset();
    }

    elapsedMs_ = result.elapsedMs;

    if (! result.ok)
    {
        state_ = State::failed;
        message_ = juce::String::fromUTF8 (result.error.c_str());
        resized();
        repaint();
        return;
    }

    if (notes.empty())
    {
        //  Said plainly rather than as "0 notes": a drum loop is a legitimate
        //  file, and the honest answer is that it has no pitch, not that the
        //  transcription failed. The alternative - writing the ghosts the model
        //  produces for percussion - was measured at 42 notes for a kick track.
        state_ = State::failed;
        message_ = "No pitched content in this selection. "
                   "Percussion and noise have no pitch to write.";
        resized();
        repaint();
        return;
    }

    //  The roll is replaced, not appended: the selection is the whole answer the
    //  user asked for, and mixing it into a pattern that was already there
    //  produces a chord of two unrelated phrases.
    auto& pattern = proc_.notePattern();
    proc_.noteSequencer().requestAllNotesOff();
    pattern.clear();

    int droppedFull = 0;
    int lo = 127;
    int hi = 0;

    for (const auto& note : notes)
    {
        if (! pattern.place (note))
            ++droppedFull;

        lo = juce::jmin (lo, note.pitch);
        hi = juce::jmax (hi, note.pitch);
    }

    proc_.notePatternChanged();

    notesPlaced_  = (int) notes.size() - droppedFull;
    notesDropped_ = result.droppedOver + droppedFull;
    rangeText_    = noteName (lo) + "-" + noteName (hi);

    state_ = State::done;

    resized();
    repaint();
}

// ---- cutting ---------------------------------------------------------------

void TranscribePage::beginCut()
{
    osui::moddrag::trace ("transcribe cut    state " + juce::String ((int) state_)
                          + "  file " + file_.getFileName()
                          + "  sel " + juce::String (selStart_, 2) + "-" + juce::String (selEnd_, 2));

    if (state_ == State::running || ! file_.existsAsFile())
        return;

    //  The audition goes first: the preview player holds the segment buffer and
    //  the cut is about to replace what the sample oscillator plays, so leaving
    //  one running over the other makes the first key of the new kit arrive as
    //  a piece of the old selection.
    stopAudition();

    kind_ = Kind::kit;

    //  The selection, not the file. Everything the user did on this page - the
    //  drag, the audition, the decision - was about that span, and cutting
    //  anything else would answer a question they did not ask.
    //
    //  firstKey 36 is C2, which leaves the octave under the kit for their own
    //  zones; 64 keys is the roll's own span, so a kit never needs a key the
    //  same performance could not play. Both defaults are the control port's,
    //  so the two doors to this cut produce the same table.
    const auto report = proc_.sliceFileSpanToKit (file_, selStart_, selEnd_ - selStart_,
                                                  file_.getFileNameWithoutExtension(),
                                                  36, 64, 0.4f);

    finishCut (report);
}

void TranscribePage::finishCut (const ErraSynthAudioProcessor::SliceKitReport& report)
{
    kitMs_ = report.milliseconds;

    //  What the engine actually handed back. A refusal's two lines are built
    //  here from these fields, so when the row says something other than what
    //  the slicer said, this is the line that separates "the engine split it
    //  differently" from "the page drew it wrongly".
    osui::moddrag::trace ("transcribe cut    result ok " + juce::String ((int) report.ok)
                          + "  pieces " + juce::String (report.pieces)
                          + "  ms " + juce::String (report.milliseconds, 1)
                          + "  headline [" + report.headline + "]"
                          + "  detail [" + report.detail + "]");

    if (! report.ok)
    {
        //  Nothing to undo: the core builds every piece first and publishes the
        //  table in one call at the end, so a refusal leaves the old zones
        //  exactly where they were. Said out loud below, because "did it wipe my
        //  kit" is the first thing a refusal makes a user ask.
        state_ = State::failed;
        message_ = report.headline.isNotEmpty() ? report.headline : report.message;

        //  Numbers, not the slicer's prose. The sentence it writes ("... A kit
        //  needs gaps between the sounds - try a shorter excerpt of one hit at a
        //  time") is 140 characters and this row has one 11px line left under
        //  the headline; printing it whole truncated at "not touch" on the first
        //  run, and it repeated the headline's diagnosis. The full sentence is
        //  still in the preset bar's status line, which is where a user goes to
        //  read why.
        const juce::String reassurance = "the zone table was not touched";

        if (report.onsetsFound > 0 && report.density > 0.0f)
            kitDetail_ = juce::String (report.onsetsFound) + " cuts in "
                       + juce::String (report.seconds, 1) + " s ("
                       + juce::String (report.density, 1) + "/s) - a kit needs gaps between hits - "
                       + reassurance;
        else if (report.detail.isNotEmpty())
            kitDetail_ = report.detail + " - " + reassurance;
        else
            kitDetail_ = reassurance;

        resized();
        repaint();
        return;
    }

    kitPieces_   = report.pieces;
    kitFirstKey_ = report.firstKey;
    kitLastKey_  = report.lastKey;
    kitDropped_  = report.droppedOver;
    kitReplaced_ = report.replacedZones;
    kitDetail_.clear();

    state_ = State::done;
    message_ = report.message;

    resized();
    repaint();

    //  Success only, and after the page has drawn its own result: a refusal is
    //  a sentence about this selection and it is read here, while a kit is
    //  played on SAMPLE. The page does the hand-over, the editor knows what a
    //  page change is.
    if (onKitReady != nullptr)
        onKitReady();
}

// ---- mouse -----------------------------------------------------------------

void TranscribePage::mouseDown (const juce::MouseEvent& e)
{
    osui::moddrag::trace ("transcribe press  at " + juce::String (e.position.x, 1)
                          + "," + juce::String (e.position.y, 1)
                          + "  state " + juce::String ((int) state_)
                          + "  wave " + waveArea().toString()
                          + "  sel " + juce::String (selStart_, 2) + "-" + juce::String (selEnd_, 2));

    if (state_ == State::empty)
    {
        if (dropArea().toFloat().contains (e.position))
            openChooser();

        return;
    }

    if (state_ == State::running || ! overWave (e.position))
        return;

    const float x  = e.position.x;
    const float xl = secondsToX (selStart_);
    const float xr = secondsToX (selEnd_);

    dragMoved_   = false;
    dragAnchorX_ = x;
    dragAnchor_  = xToSeconds (x);
    dragSelStart_ = selStart_;
    dragSelEnd_   = selEnd_;

    if (std::abs (x - xl) <= kHandleGrab)
    {
        grab_ = Grab::leftEdge;
    }
    else if (std::abs (x - xr) <= kHandleGrab)
    {
        grab_ = Grab::rightEdge;
    }
    else if (x > xl && x < xr)
    {
        //  Inside the selection: audition. If the press then travels, mouseDrag
        //  converts it into a move and stops the sound - so "hold to hear it" and
        //  "drag it later" are the same press, with no modifier key to discover.
        grab_ = Grab::move;
        startAudition();
    }
    else
    {
        grab_ = Grab::create;
        selStart_ = selEnd_ = dragAnchor_;
        clampSelection();
        repaint();
    }
}

void TranscribePage::mouseDrag (const juce::MouseEvent& e)
{
    if (grab_ == Grab::none)
        return;

    if (! dragMoved_ && std::abs (e.position.x - dragAnchorX_) > kMoveSlop)
    {
        dragMoved_ = true;

        osui::moddrag::trace ("transcribe drag   at " + juce::String (e.position.x, 1)
                              + "," + juce::String (e.position.y, 1)
                              + "  grab " + juce::String ((int) grab_)
                              + "  span " + juce::String (dragSelEnd_ - dragSelStart_, 3));
    }

    const double at = xToSeconds (e.position.x);

    //  A selection that already covers the whole file has nowhere to move to:
    //  the clamp two blocks down would swallow every pixel of the drag and the
    //  page would look dead - which is exactly how it was reported. Same press,
    //  the other meaning. With nothing left to move, a drag from inside means
    //  "make the selection this", which is the only thing it could mean.
    if (grab_ == Grab::move
        && seconds_ - (dragSelEnd_ - dragSelStart_) <= 1.0e-9)
    {
        stopAudition();
        grab_ = Grab::create;
        selStart_ = selEnd_ = dragAnchor_;
    }

    if (grab_ == Grab::move)
    {
        if (! dragMoved_)
            return;

        stopAudition();

        const double delta = xToSeconds (e.position.x) - xToSeconds (dragAnchorX_);
        const double span  = dragSelEnd_ - dragSelStart_;

        selStart_ = juce::jlimit (0.0, juce::jmax (0.0, seconds_ - span), dragSelStart_ + delta);
        selEnd_   = selStart_ + span;

        repaint();
        return;
    }

    if (grab_ == Grab::create)
    {
        selStart_ = juce::jmin (dragAnchor_, at);
        selEnd_   = juce::jmax (dragAnchor_, at);
    }
    else if (grab_ == Grab::leftEdge)
    {
        selStart_ = juce::jmin (at, selEnd_ - kMinSelection);
    }
    else if (grab_ == Grab::rightEdge)
    {
        selEnd_ = juce::jmax (at, selStart_ + kMinSelection);
    }

    clampSelection();
    repaint();
}

void TranscribePage::mouseUp (const juce::MouseEvent&)
{
    stopAudition();
    grab_ = Grab::none;
    dragMoved_ = false;
}

void TranscribePage::mouseMove (const juce::MouseEvent& e)
{
    const bool over = state_ == State::empty
                        ? dropArea().toFloat().contains (e.position)
                        : overWave (e.position);

    if (over != hovering_)
    {
        hovering_ = over;
        repaint();
    }

    if (state_ == State::empty || ! over)
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    const float x = e.position.x;
    const bool nearEdge = std::abs (x - secondsToX (selStart_)) <= kHandleGrab
                       || std::abs (x - secondsToX (selEnd_)) <= kHandleGrab;

    const bool inside = x > secondsToX (selStart_) && x < secondsToX (selEnd_);

    //  Three cursors for three gestures, because the wave area carries all of
    //  them and had only one before: an arrow everywhere said "nothing here is
    //  draggable", which is what a user reads as a dead page.
    setMouseCursor (nearEdge ? juce::MouseCursor::LeftRightResizeCursor
                             : inside ? juce::MouseCursor::DraggingHandCursor
                                      : juce::MouseCursor::CrosshairCursor);
}

void TranscribePage::mouseExit (const juce::MouseEvent&)
{
    if (hovering_)
    {
        hovering_ = false;
        repaint();
    }
}

// ---- drag and drop ---------------------------------------------------------

bool TranscribePage::isInterestedInFileDrag (const juce::StringArray& files)
{
    return ! files.isEmpty() && isAudioFile (juce::File (files[0]));
}

void TranscribePage::fileDragEnter (const juce::StringArray&, int, int)
{
    dragOver_ = true;
    repaint();
}

void TranscribePage::fileDragExit (const juce::StringArray&)
{
    dragOver_ = false;
    repaint();
}

void TranscribePage::filesDropped (const juce::StringArray& files, int, int)
{
    //  fileDragExit is not guaranteed after a drop, so the flag is cleared here
    //  as well as in the exit callback.
    dragOver_ = false;

    if (files.isEmpty())
    {
        repaint();
        return;
    }

    const juce::File file (files[0]);

    if (file.existsAsFile())
        loadFile (file);
    else
        repaint();
}

// ---- painting --------------------------------------------------------------

void TranscribePage::dress (juce::TextButton& b, bool on)
{
    b.setClickingTogglesState (false);
    b.setWantsKeyboardFocus (false);
    ostheme::skinColour (b, juce::TextButton::buttonColourId,
                         on ? kHeadingBg : kWidgetBg, on ? -1.0f : 0.9f);
    ostheme::skinColour (b, juce::TextButton::textColourOffId,
                         on ? kHeadingText : kOffText);
}

void TranscribePage::paint (juce::Graphics& g)
{
    paintHeader (g);

    if (state_ == State::empty)
    {
        paintDropArea (g);

        if (message_.isNotEmpty())
        {
            g.setColour (kDanger);
            g.setFont (juce::Font (juce::FontOptions (12.0f)));
            g.drawFittedText (message_,
                              dropArea().translated (0, 12).withTrimmedTop (dropArea().getHeight())
                                          .withHeight (36),
                              juce::Justification::centredTop, 2);
        }

        return;
    }

    paintFileRow (g);
    paintWave (g);
    paintSelectionRow (g);
    paintActionRow (g);
    paintStatus (g);
}

void TranscribePage::paintHeader (juce::Graphics& g)
{
    auto r = content();

    g.setColour (kHeadingText);
    g.setFont (juce::Font (juce::FontOptions (16.0f)));
    g.drawText ("TRANSCRIBE", r.removeFromTop (24), juce::Justification::centredLeft);

    g.setColour (kBorder.withAlpha (0.35f));
    g.fillRect (r.removeFromTop (1));

    r.removeFromTop (osui::metrics::kGap);

    g.setColour (kBodyText);
    g.setFont (juce::Font (juce::FontOptions (12.0f)));
    g.drawText ("A recording goes in, notes come out.",
                r.removeFromTop (18), juce::Justification::centredLeft);
}

void TranscribePage::paintDropArea (juce::Graphics& g)
{
    auto r = dropArea().toFloat();
    const bool lit = dragOver_ || hovering_;

    g.setColour (lit ? kCardBg : kPlotBg);
    g.fillRoundedRectangle (r, 6.0f);

    //  A dashed edge: the only dashed thing on the page, which is what makes it
    //  read as "a place to put something" rather than as a panel.
    juce::Path outline;
    outline.addRoundedRectangle (r, 6.0f);

    juce::Path dashed;
    const float dashes[] = { 5.0f, 4.0f };
    juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);

    g.setColour (lit ? kHeadingText.withAlpha (0.55f) : kBorder.withAlpha (0.6f));
    g.fillPath (dashed);

    const float midY = r.getCentreY();

    g.setColour (kBodyText);
    g.setFont (juce::Font (juce::FontOptions (14.0f)));
    g.drawText ("Drop audio here, or click to choose",
                r.withY (midY - 22.0f).withHeight (20.0f),
                juce::Justification::centred);

    g.setColour (kOffText);
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText ("wav  mp3  flac  ogg  aiff  m4a",
                r.withY (midY + 2.0f).withHeight (16.0f),
                juce::Justification::centred);

    g.drawText ("Transcribes " + juce::String (barsSeconds(), 1) + " s at "
                    + juce::String (currentBpm(), 0) + " BPM - the whole roll",
                r.withY (midY + 22.0f).withHeight (16.0f),
                juce::Justification::centred);
}

void TranscribePage::paintFileRow (juce::Graphics& g)
{
    auto r = fileRow();

    g.setColour (kHeadingText);
    g.setFont (juce::Font (juce::FontOptions (13.0f)));
    g.drawText (file_.getFileName(), r.withTrimmedRight (160),
                juce::Justification::centredLeft, true);

    const juce::String info = minutesSeconds (seconds_) + "   "
                            + juce::String (rate_ / 1000.0, 1) + " kHz   "
                            + juce::String (seconds_, 2) + " s";

    g.setColour (kOffText);
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText (info, r.withTrimmedRight (160), juce::Justification::centredRight);
}

void TranscribePage::paintWave (juce::Graphics& g)
{
    auto r = waveArea().toFloat();

    if (r.getWidth() <= 0.0f || r.getHeight() <= 0.0f)
        return;

    g.setColour (kPlotBg);
    g.fillRoundedRectangle (r, 4.0f);

    const float mid = r.getCentreY();

    const float x0 = secondsToX (selStart_);
    const float x1 = secondsToX (selEnd_);

    auto sel = juce::Rectangle<float>::leftTopRightBottom (x0, r.getY(),
                                                           juce::jmax (x0 + 1.0f, x1), r.getBottom())
                   .getIntersection (r);

    if (! sel.isEmpty())
    {
        g.setColour (kHeadingText.withAlpha (0.06f));
        g.fillRect (sel);
    }

    const int w = (int) r.getWidth();

    if (w > 0 && ! peaksLo_.empty())
    {
        const int buckets = (int) peaksLo_.size();
        const float half = r.getHeight() * 0.46f;

        g.setColour (kBodyText.withAlpha (0.55f));

        for (int x = 0; x < w; ++x)
        {
            const int b = juce::jlimit (0, buckets - 1, (int) ((juce::int64) x * buckets / w));
            const float top = mid - peaksHi_[(size_t) b] * half;
            const float bot = mid - peaksLo_[(size_t) b] * half;

            g.drawVerticalLine ((int) (r.getX() + (float) x),
                                juce::jmin (top, bot),
                                juce::jmax (top, bot) + 1.0f);
        }
    }

    g.setColour (kBorder.withAlpha (0.3f));
    g.drawHorizontalLine ((int) mid, r.getX(), r.getRight());

    if (! sel.isEmpty())
    {
        g.setColour (kHeadingText.withAlpha (0.8f));
        g.fillRect (juce::Rectangle<float> (sel.getX(), r.getY(), 2.0f, r.getHeight()));
        g.fillRect (juce::Rectangle<float> (sel.getRight() - 2.0f, r.getY(), 2.0f, r.getHeight()));

        //  The grips, so the edges look draggable rather than merely coloured.
        const float gripH = juce::jmin (18.0f, r.getHeight() * 0.3f);

        g.fillRect (juce::Rectangle<float> (sel.getX() - 1.0f, mid - gripH * 0.5f, 4.0f, gripH));
        g.fillRect (juce::Rectangle<float> (sel.getRight() - 3.0f, mid - gripH * 0.5f, 4.0f, gripH));
    }

    //  Where the audition has got to. Without it a held press and a dead page
    //  look identical: the sound may or may not be reaching the output, and
    //  nothing on screen moves. Only drawn while auditioning, because a playhead
    //  left parked on the selection would read as a marker the user placed.
    if (auditioning_)
    {
        const float phase = proc_.samplePreviewPhase();

        if (phase >= 0.0f)
        {
            const double at = selStart_ + (selEnd_ - selStart_) * (double) phase;
            const float px = secondsToX (at);

            if (px >= r.getX() && px <= r.getRight())
            {
                g.setColour (kAccentFilter.base);
                g.fillRect (juce::Rectangle<float> (px - 1.0f, r.getY(), 2.0f, r.getHeight()));
            }
        }
    }
}

void TranscribePage::paintSelectionRow (juce::Graphics& g)
{
    auto r = selectionRow();

    g.setColour (kBodyText);
    g.setFont (juce::Font (juce::FontOptions (12.0f)));

    const juce::String text = "Selection  " + juce::String (selStart_, 2)
                            + " - " + juce::String (selEnd_, 2) + " s   ("
                            + juce::String (selEnd_ - selStart_, 2) + " s)";

    g.drawText (text, r, juce::Justification::centredLeft);

    g.setColour (kOffText.withAlpha (0.85f));
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText (auditioning_ ? "playing the selection" : "hold the selection to hear it",
                r, juce::Justification::centredRight);
}

void TranscribePage::paintActionRow (juce::Graphics& g)
{
    auto r = actionRow();
    r.removeFromLeft (kTranscribeW + osui::metrics::kGap + kCutW
                      + osui::metrics::kGapSection);

    g.setColour (kOffText.withAlpha (0.85f));
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText ("Both replace what is there", r, juce::Justification::centredLeft);
}

void TranscribePage::paintStatus (juce::Graphics& g)
{
    auto r = statusRow();

    if (r.getHeight() <= 2)
        return;

    if (state_ == State::running)
    {
        const double elapsed = juce::Time::getMillisecondCounterHiRes() - jobStartedAt_;

        g.setColour (kBodyText);
        g.setFont (juce::Font (juce::FontOptions (13.0f)));
        g.drawText ("Analysing " + juce::String (elapsed / 1000.0, 2) + " s",
                    r.removeFromTop (20), juce::Justification::centredLeft);

        //  An indeterminate bar: the model decodes in windows and does not
        //  report progress, so a percentage here would be invented. What is
        //  honest is that something is happening.
        auto bar = r.removeFromTop (3).toFloat().withTrimmedRight (r.getWidth() / 2);

        g.setColour (kBorder.withAlpha (0.35f));
        g.fillRect (bar);

        const double phase = std::fmod (elapsed / 900.0, 1.0);
        const float span = bar.getWidth() * 0.6f;
        const float x = bar.getX() + (float) phase * (bar.getWidth() - span);

        g.setColour (kHeadingText.withAlpha (0.55f));
        g.fillRect (juce::Rectangle<float> (x, bar.getY(), span, bar.getHeight()));

        return;
    }

    //  The two exits share this row and never its words. "35 hits C2-A#4" read
    //  as a transcription would be a lie about what is on the roll, and
    //  "35 notes" read as a kit would be a lie about what the keyboard holds.
    if (kind_ == Kind::kit)
    {
        if (state_ == State::done)
        {
            g.setColour (kHeadingText);
            g.setFont (juce::Font (juce::FontOptions (14.0f)));
            g.drawText (juce::String (kitPieces_) + (kitPieces_ == 1 ? " hit   " : " hits   ")
                            + keyName (kitFirstKey_) + "-" + keyName (kitLastKey_)
                            + "   " + juce::String (juce::roundToInt (kitMs_)) + " ms",
                        r.removeFromTop (20), juce::Justification::centredLeft);

            juce::String dim = kitReplaced_ > 0
                                 ? "Replaced " + juce::String (kitReplaced_)
                                       + (kitReplaced_ == 1 ? " zone" : " zones") + " on SAMPLE"
                                 : "On SAMPLE now";

            if (kitDropped_ > 0)
                dim << "   -   " << juce::String (kitDropped_)
                    << (kitDropped_ == 1 ? " hit" : " hits") << " fell past the last key";

            g.setColour (kOffText.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawText (dim, r.removeFromTop (16), juce::Justification::centredLeft);

            return;
        }

        if (state_ == State::failed)
        {
            g.setColour (kDanger);
            g.setFont (juce::Font (juce::FontOptions (12.0f)));
            g.drawFittedText (message_, r.removeFromTop (26), juce::Justification::topLeft, 2);

            //  The evidence, or the reassurance - whichever this refusal has.
            //  The headline above is the sentence that has to be read; this one
            //  is the number under it, and finishCut decides which it is.
            g.setColour (kOffText.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawFittedText (kitDetail_.isNotEmpty() ? kitDetail_
                                                      : juce::String ("the zone table was not touched"),
                              r.removeFromTop (16), juce::Justification::centredLeft, 1);

            return;
        }

        return;
    }

    if (state_ == State::done)
    {
        g.setColour (kHeadingText);
        g.setFont (juce::Font (juce::FontOptions (14.0f)));
        g.drawText (juce::String (notesPlaced_) + " notes   " + rangeText_
                        + "   " + juce::String (juce::roundToInt (elapsedMs_)) + " ms",
                    r.removeFromTop (20), juce::Justification::centredLeft);

        if (notesDropped_ > 0)
        {
            g.setColour (kMinor);
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawText (juce::String (notesDropped_)
                            + " note(s) fell past the end of the roll and were dropped",
                        r.removeFromTop (16), juce::Justification::centredLeft);
        }

        g.setColour (kOffText.withAlpha (0.8f));
        g.setFont (juce::Font (juce::FontOptions (11.0f)));
        g.drawText ("On the piano roll now. Switch to ROLL to edit or play it.",
                    r.removeFromTop (16), juce::Justification::centredLeft);

        return;
    }

    if (state_ == State::failed)
    {
        g.setColour (kDanger);
        g.setFont (juce::Font (juce::FontOptions (12.0f)));
        g.drawFittedText (message_, r.removeFromTop (34), juce::Justification::topLeft, 2);
    }
}

} // namespace osui
