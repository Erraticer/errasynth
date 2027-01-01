#include "TranscribePage.h"
#include "ExportDialog.h"
#include "UiSettings.h"
#if ! JUCE_LINUX
 #include "Transcribe/TranscribePaths.h"
#endif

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

constexpr int kHeaderH = 36;
constexpr int kFileRowH   = 24;
constexpr int kSelRowH    = 30;
constexpr int kActionRowH = 30;
constexpr int kStatusRowH = 52;

//  The scope chips. They only exist when the file is longer than the roll -
//  a chip that toggles between two names for the same span is a question the
//  user cannot answer wrong, which is worse than not asking.
constexpr int kScopeSelW = 78;
constexpr int kScopeAllW = 84;


//  The hand-over, on the result line, and the three "not quite" knobs on the
//  line under it. Two rows rather than one because they are two different
//  offers: one leaves for the kit, the other changes what the kit is. Widths are
//  what the words need at the size a 20 px button gets, plus a little.
constexpr int kOpenKitW  = 148;
constexpr int kLayersW   = 100;
constexpr int kMoreHitsW = 84;      //  "more sounds" is the wider of the two labels
constexpr int kFewerHitsW = 94;     //  "fewer sounds"
constexpr int kBaseKeyW  = 76;
constexpr int kKitBtnGap = 6;
constexpr int kKitKnobsW = kMoreHitsW + kKitBtnGap + kFewerHitsW + kKitBtnGap + kBaseKeyW;

//  Wide enough for "cut anyway (64)" at 20 px, which is the widest the label
//  gets: the count is capped by the same maxKeys the cut is, and 64 is the
//  ceiling the page asks for.
constexpr int kCutAnywayW = 126;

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

bool isAudioFile (const juce::File& f)
{
    return f.hasFileExtension ("wav;mp3;flac;ogg;aiff;aif;m4a");
}

} // namespace

// A child of the page, so no extra native window can outlive the plug-in.
// It consumes hits over the draft only. Changing tab cancels the question.
class TranscribePage::ReplacePrompt final : public juce::Component
{
public:
    ReplacePrompt (TranscribePage& owner, KitTarget target, std::uint64_t version)
        : page (owner), seen (target), draft (version)
    {
        setComponentID ("sliceReplace");
        setWantsKeyboardFocus (true);
        const bool zh = UiSettings::get().factLanguage().equalsIgnoreCase ("zh");
        const auto tr = [zh] (const char* en, const char* cn)
        {
            return juce::String::fromUTF8 (zh ? cn : en);
        };
        title = tr ("Replace the contents of SAMPLE?", "替换 SAMPLE 中的采样？");
        const auto count = (int) page.kit_.clips.size();
        if (zh)
            body = tr ("", "将现有的 ") + juce::String (seen.zones) + tr ("", " 个分区替换为 ")
                 + juce::String (count) + tr ("", " 个切片。原音频文件不变。");
        else
            body = "Replace " + juce::String (seen.zones) + (seen.zones == 1 ? " zone with " : " zones with ")
                 + juce::String (count) + (count == 1 ? " slice. " : " slices. ") + "Source files stay intact.";
        detail = page.slicesOnly_ ? tr ("SAMPLE on. Turn off oscillators and legato.", "启用 SAMPLE，关闭振荡器和连奏。")
                                  : tr ("SAMPLE on. Keep oscillators and legato as set.", "启用 SAMPLE，保留振荡器和连奏设置。");
        no.setButtonText (tr ("No, keep", "否，保留"));
        yes.setButtonText (tr ("Yes, replace", "是，替换"));
        no.setComponentID ("sliceKeep");
        yes.setComponentID ("sliceReplaceYes");
        page.dress (no, false);
        page.dress (yes, true);
        no.onClick = [this] { page.cancelReplace(); };
        yes.onClick = [this]
        {
            if (! isShowing()) return;
            page.cancelReplace();
            if (page.draftVersion_ == draft) page.applyKit (seen, true);
        };
        addAndMakeVisible (no);
        addAndMakeVisible (yes);
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::escapeKey || k == juce::KeyPress::returnKey)
            page.cancelReplace();
        return true;
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.34f));
        auto r = box();
        g.setColour (kCardBg);
        g.fillRoundedRectangle (r.toFloat(), 10.0f);
        g.setColour (kBorder);
        g.drawRoundedRectangle (r.toFloat(), 10.0f, 1.0f);
        r = r.reduced (22, 14);
        g.setColour (kHeadingText);
        g.setFont (osui::labelFont (19.0f));
        g.drawFittedText (title, r.removeFromTop (34), juce::Justification::centredLeft, 1);
        g.setColour (kBodyText);
        g.setFont (osui::labelFont (15.0f));
        g.drawFittedText (body, r.removeFromTop (36), juce::Justification::centredLeft, 2);
        g.setColour (kOffText);
        g.drawFittedText (detail, r.removeFromTop (30), juce::Justification::centredLeft, 2);
    }

    void resized() override
    {
        auto row = box().reduced (22, 16).removeFromBottom (32);
        yes.setBounds (row.removeFromRight (134));
        row.removeFromRight (10);
        no.setBounds (row.removeFromRight (110));
    }

private:
    juce::Rectangle<int> box() const { return getLocalBounds().withSizeKeepingCentre (juce::jmin (506, getWidth() - 12), 176); }
    TranscribePage& page;
    const KitTarget seen;
    const std::uint64_t draft;
    juce::String title, body, detail;
    juce::TextButton no, yes;
};

void TranscribePage::cancelReplace()
{
    if (replace_ && replace_->isVisible())
    {
        replace_->setVisible (false);
        if (isShowing()) focusDraft();
    }
}

void TranscribePage::checkAppliedBank()
{
    if (applied_ && ! sentBank_.sameBank (proc_.kitTarget()))
    {
        applied_ = false;
        kitNotice_ = "SAMPLE changed. Your slice draft is still here.";
        resized();
        repaint();
    }
}

void TranscribePage::requestKitTransfer()
{
    if (state_ != State::done || kind_ != Kind::kit || kit_.clips.empty()
        || moving_ >= 0 || (replace_ && replace_->isVisible())) return;
    if (applied_)
    {
        checkAppliedBank();
        if (applied_ && onKitReady) onKitReady();
        return;
    }
    const auto target = proc_.kitTarget();
    if (target.empty) { applyKit (target, false); return; }
    stopAudition();
    replace_ = std::make_unique<ReplacePrompt> (*this, target, draftVersion_);
    replace_->setBounds (getLocalBounds());
    addAndMakeVisible (*replace_);
    replace_->toFront (true);
    if (replace_->isShowing()) replace_->grabKeyboardFocus();
}

void TranscribePage::applyKit (KitTarget target, bool confirmed)
{
    if (state_ != State::done || kind_ != Kind::kit || applied_ || ! isShowing()) return;
    stopAudition();
    using Result = ErraSynthAudioProcessor::KitResult;
    kitNotice_.clear();
    const auto result = proc_.publishKit (kit_, target, confirmed, slicesOnly_);
    applied_ = result == Result::ok;
    if (applied_) sentBank_ = proc_.kitTarget();
    else if (result == Result::targetChanged)
        kitNotice_ = "SAMPLE changed or is busy. Check it and send again.";
    else
        kitNotice_ = "Cannot send. Check the slice lengths and MIDI range.";
    resized();
    repaint();
}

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
    //  The drawn blocks first, so they sit under the buttons in z-order: a zone
    //  is a colour record, not a surface, and the widgets below must stay the
    //  things that are drawn last.
    for (auto* z : { &headerZone_, &fileZone_, &dropZone_, &waveZone_, &selZone_, &statusZone_ })
        addChildComponent (z);

    setWantsKeyboardFocus (true);
    for (auto* b : { &loop_, &manual_, &undoCut_, &deleteCut_, &tap_ })
    {
        dress (*b, false);
        addChildComponent (b);
    }
    loop_.onClick = [this]
    {
        if (state_ == State::loaded) manualDraft();
        if (editable()) toggleLoop();
    };
    manual_.onClick = [this] { manualDraft(); };
    undoCut_.onClick = [this] { undoCut(); };
    deleteCut_.onClick = [this] { eraseCut(); };
    tap_.onClick = [this] { tapCut(); };
    manual_.setTooltip ("Start with one slice. Loop and tap T, or double-click on the waveform.");
    for (auto* b : { &pauses_, &grid_, &minus_, &plus_, &back_, &next_ })
    {
        dress (*b, false);
        addChildComponent (b);
    }
    pauses_.setTooltip ("Split after quiet gaps. Try this on speech, vocals or separate notes.");
    pauses_.onClick = [this] { splitSelection (Method::pauses, divisions_); };
    grid_.setTooltip ("Divide the selection evenly. The original pitch and speed stay unchanged.");
    grid_.onClick = [this] { splitSelection (Method::grid, divisions_); };
    minus_.setTooltip ("Halve the grid count and split the selection");
    plus_.setTooltip ("Double the grid count and split the selection");
    minus_.onClick = [this] { splitSelection (Method::grid, divisions_ / 2); };
    plus_.onClick = [this] { splitSelection (Method::grid, divisions_ * 2); };
    back_.setTooltip ("Previous nine slices  [");
    next_.setTooltip ("Next nine slices  ]");
    back_.onClick = [this] { changeBank (-1); };
    next_.onClick = [this] { changeBank (1); };
    for (int i = 0; i < 9; ++i)
    {
        pads_[i].onClick = [this, i]
        {
            if (! editable() || moving_ >= 0 || bank_ + i >= kitPieces_) return;
            focusDraft();
            auditionSlice (bank_ + i);
        };
        addChildComponent (&pads_[i]);
    }
    loop_.setTooltip ("Loop the original selection at its recorded speed. Esc stops.");
    undoCut_.setTooltip ("Undo a marker edit only. Does not restore SAMPLE zones.");
    choose_.setButtonText ("Choose...");
    dress (choose_, false);
    choose_.onClick = [this] { openChooser(); };
    choose_.setTooltip ("Choose audio (WAV, MP3, FLAC, OGG, AIFF, M4A)");
    addAndMakeVisible (choose_);

    clear_.setButtonText ("Clear");
    dress (clear_, false);
    clear_.onClick = [this] { clearFile(); };
    clear_.setTooltip ("Unload this file and go back to the drop area");
    addAndMakeVisible (clear_);

    transcribe_.setButtonText ("Melody to MIDI");
    dress (transcribe_, true);
   #if JUCE_LINUX
    transcribe_.setButtonText ("Melody off");
    transcribe_.setEnabled (false);
    transcribe_.setTooltip ("Melody detection needs ONNX. Slice audio and export slice MIDI on Linux.");
   #else
    transcribe_.onClick = [this] { if (confirmSwitch ("Melody to MIDI")) beginTranscribe(); };
    transcribe_.setTooltip ("Analyse the selection without changing PROJECT");
   #endif
    addAndMakeVisible (transcribe_);

    cut_.setButtonText ("Transients");
    dress (cut_, false);
    cut_.onClick = [this]
    {
        if (! confirmSwitch ("Transients")) return;
        cutOnePerSound_ = false;
        beginCut (false);
    };
    cut_.setTooltip ("Split on attacks, keeping the original order and timing");
    addAndMakeVisible (cut_);

    //  The refusal's way out. It lives here rather than in the constructor's
    //  result group for one reason: it is not an offer to change the *result*,
    //  it is the offer to have one at all. The text carries the count - "cut
    //  anyway (64)" - because the price of pressing it is that 64 is all there
    //  is room for, and that number is the refusal's own arithmetic, not a
    //  guess: the engine computes it from the same onset list the guard looked
    //  at, so the promise and the delivery cannot disagree.
    cutAnyway_.setButtonText ("cut anyway");
    //  Filled, unlike its neighbour on the action row. `Cut to kit` is outline
    //  because "two filled buttons read as pick one of these" - but this row has
    //  no second offer: it exists only on a refusal, and the first snapshot of
    //  it showed the outline pill reading as a disabled ghost (grey on grey, in
    //  the same tone as the evidence line beside it). Here the fill *is* the
    //  message: this is the way forward.
    dress (cutAnyway_, true);
    cutAnyway_.onClick = [this] { beginCut (true); };
    cutAnyway_.setTooltip ("Cut it into keys anyway: one cut per equal window across the "
                           "selection, so the whole span is covered instead of the first few seconds");
    addAndMakeVisible (cutAnyway_);

    //  Scope. Both chips are the same action ("what gets cut"), so they read as
    //  a pair rather than as two more buttons: the chosen one is filled, the
    //  other is outline. No third state and no default-looking chip, because
    //  there is no third answer.
    scopeSel_.setButtonText ("Selection");
    dress (scopeSel_, true);
    scopeSel_.onClick = [this] { if (cutWholeFile_ && confirmSwitch ("Selection")) { cutWholeFile_ = false; discardDraft(); } };
    scopeSel_.setTooltip ("Cut the highlighted part of the waveform");
    addAndMakeVisible (scopeSel_);

    scopeAll_.setButtonText ("Whole file");
    dress (scopeAll_, false);
    scopeAll_.onClick = [this] { if (! cutWholeFile_ && confirmSwitch ("Whole file")) { cutWholeFile_ = true; discardDraft(); } };
    scopeAll_.setTooltip ("Cut the whole file - the roll can only hold "
                          + juce::String (barsSeconds(), 0) + " s, but a kit can be longer");
    addAndMakeVisible (scopeAll_);

    perSound_.setButtonText ("Group sounds");
    dress (perSound_, false);
    perSound_.onClick = [this]
    {
        if (! confirmSwitch ("Group sounds")) return;
        cutOnePerSound_ = true;
        beginCut (false);
    };
    perSound_.setTooltip ("Detect attacks and keep a representative of each similar sound. No timing sequence.");
    addAndMakeVisible (perSound_);

    //  The three knobs the result row offers after a cut. They are phrased by
    //  what the user gets ("More cuts"), not by what the detector calls the
    //  number it changes, because the detector's word for it - margin - appears
    //  nowhere else on this page or any other.
    //
    //  Under "Per sound" the pair means something else, and the label says which
    //  (see resized): how far apart two hits may be and still be one instrument.
    //  Same two buttons, because it is the same question - "give me more keys" -
    //  and the mechanism behind it is the only thing that changed.
    moreHits_.setButtonText ("More cuts");
    dress (moreHits_, false);
    moreHits_.onClick = [this] { nudge (true); };
    moreHits_.setTooltip ("Lower the detector's threshold and cut again: quieter "
                          "transients start counting as hits");
    addAndMakeVisible (moreHits_);

    fewerHits_.setButtonText ("Fewer cuts");
    dress (fewerHits_, false);
    fewerHits_.onClick = [this] { nudge (false); };
    fewerHits_.setTooltip ("Raise the detector's threshold and cut again: the "
                           "quiet pieces between the obvious hits stop counting");
    addAndMakeVisible (fewerHits_);

    baseKey_.setButtonText ("start at C2");
    dress (baseKey_, false);
    baseKey_.onClick = [this]
    {
        if (! editable()) { recut (cutFirstKey_ == 36 ? 12 : -12, 0.0f); return; }
        kit_.firstKey = cutFirstKey_ = cutFirstKey_ == 36 ? 48 : 36;
        kitFirstKey_ = cutFirstKey_;
        kitLastKey_ = kitFirstKey_ + kitPieces_ - 1;
        refreshSequence();
        resized();
        repaint();
        focusDraft();
    };
    baseKey_.setTooltip ("Change the first MIDI key");
    addAndMakeVisible (baseKey_);

    //  The hand-over. Not a jump on success: the row it sits in is where the
    //  three knobs above live, and a page that leaves on its own takes them
    //  away from the user at the moment they are most likely to want them.
    openKit_.setButtonText ("Open in SAMPLE");
    dress (openKit_, true);
    send_.setButtonText ("MIDI...");
    dress (send_, false);
    send_.onClick = [this] { sendMidi(); };
    addChildComponent (send_);
    openKit_.setComponentID ("sliceSend");
    openKit_.onClick = [this] { requestKitTransfer(); };
    layers_.setComponentID ("sliceLayers");
    layers_.onClick = [this]
    {
        slicesOnly_ = ! slicesOnly_;
        resized();
        repaint();
    };
    addAndMakeVisible (layers_);
    addAndMakeVisible (openKit_);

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
    checkAppliedBank();
}

void TranscribePage::timerCallback()
{
    if (state_ == State::running)
        repaint (statusRow());

    if (looping_)
    {
        if (! proc_.ownsWavePreview (clipPreview_) || proc_.samplePreviewPhase() < 0.0f)
            stopAudition();
        repaint (waveArea());
        return;
    }
    if (auditioning_)
    {
        //  The player reports -1 once the segment has run out, which is the only
        //  end-of-audition signal there is. Until then the playhead moves, and
        //  that movement is the feedback that says the press was heard.
        if (! proc_.ownsWavePreview (clipPreview_) || proc_.samplePreviewPhase() < 0.0f)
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
    return content().removeFromTop (kHeaderH - 4);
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


//  Places the colour records over the blocks paint() draws. Kept next to
//  resized() because it answers to the same rectangles: if a block moves, the
//  zone has to move with it or the designer points at yesterday's pixels.
void TranscribePage::placeZones()
{
    const bool haveFile = state_ != State::empty;

    //  The title and the rule under it are on screen in every state.
    headerZone_.setBounds (content().removeFromTop (kHeaderH));
    headerZone_.setVisible (true);

    //  One body or the other: the drop box exists only while there is no file,
    //  and the three rows under the header only once there is one. A zone left
    //  standing over a block that is not painted is worse than no zone at all -
    //  it answers the click with a colour the page is not showing.
    dropZone_.setVisible (! haveFile);
    fileZone_.setVisible (haveFile);
    waveZone_.setVisible (haveFile);
    selZone_.setVisible (haveFile);

    //  paintStatus() draws nothing at all for a file that has just been loaded -
    //  the row is reserved for a progress line, a result or a refusal - so the
    //  record is held back with it. The narrow rule is `state_` and not the row's
    //  height: a zone that names `danger` over an empty band would offer a colour
    //  the page is not showing, which is the same class of lie as no zone at all.
    statusZone_.setVisible (haveFile && statusRow().getHeight() > 2
                            && state_ != State::loaded);

    if (! haveFile)
    {
        dropZone_.setBounds (dropArea());
        return;
    }

    fileZone_.setBounds (fileRow());
    waveZone_.setBounds (waveArea());
    selZone_.setBounds (selectionRow());
    statusZone_.setBounds (statusRow());
}

void TranscribePage::resized()
{
    if (replace_) replace_->setBounds (getLocalBounds());
    osui::moddrag::trace ("transcribe resize h " + juce::String (getHeight())
                          + "  wave " + waveArea().toString()
                          + "  sel " + selectionRow().toString()
                          + "  action " + actionRow().toString());

    const bool haveFile = state_ != State::empty;
    const bool running  = state_ == State::running;

    placeZones();

    choose_.setEnabled (! running);
   #if ! JUCE_LINUX
    transcribe_.setEnabled (! running);
   #endif
    choose_.setVisible (haveFile);
    clear_.setVisible (haveFile && ! running);
    transcribe_.setVisible (haveFile);

    //  A cut shares the status row, so it cannot be started while a
    //  transcription is in flight - that one reports back into this page's
    //  status row, and two jobs writing one sentence is how the first result
    //  gets read as the second. Disabled rather than hidden: a button that
    //  vanishes and returns makes the row jump under the pointer.
    cut_.setVisible (haveFile);
    cut_.setEnabled (! running);

    //  The scope chips ask a question that only exists for material the roll
    //  cannot hold: with a short file "whole file" and "selection" name the same
    //  seconds, and a chip that cannot change the answer teaches the user that
    //  chips here do nothing.
    const bool scopeVisible = haveFile && scopeWholeAvailable();

    scopeSel_.setVisible (scopeVisible);
    scopeAll_.setVisible (scopeVisible);
    scopeSel_.setEnabled (! running);
    scopeAll_.setEnabled (! running);

    if (scopeVisible)
    {
        dress (scopeSel_, ! cutWholeFile_);
        dress (scopeAll_,   cutWholeFile_);
    }

    for (auto* b : { &perSound_, &manual_, &pauses_, &grid_, &minus_, &plus_ })
    {
        b->setVisible (haveFile);
        b->setEnabled (! running);
    }
    minus_.setEnabled (! running && divisions_ > 2);
    plus_.setEnabled (! running && divisions_ < 64);
    grid_.setButtonText ("Grid " + juce::String (divisions_));
    layoutPads();

    //  The result row's buttons live and die with the kit they describe. No
    //  "disabled while empty" state: before the first cut there is no result to
    //  act on, and a row of grey words is worse than a row of none.
    const bool kitVisible = haveFile && ! running && kind_ == Kind::kit && state_ == State::done;

    moreHits_.setVisible (kitVisible);
    fewerHits_.setVisible (kitVisible);
    baseKey_.setVisible (kitVisible);
    openKit_.setVisible (kitVisible);
    openKit_.setEnabled (kitVisible && ! kit_.clips.empty());
    openKit_.setButtonText (applied_ ? "Open in SAMPLE" : "Send to SAMPLE");
    openKit_.setTooltip (applied_ ? "Open the mapped zones in SAMPLE"
                                 : "Map one slice per MIDI key. Existing zones require confirmation. Undo restores the previous sound.");
    layers_.setVisible (kitVisible && ! applied_);
    layers_.setButtonText (slicesOnly_ ? "Slices only" : "Keep OSCs");
    layers_.setTooltip (slicesOnly_ ? "Send with oscillators and legato off. Click to keep those layers."
                                   : "Keep oscillators and legato. Click for just the slices.");
    dress (layers_, slicesOnly_);
    const bool edit = editable();
    if (kitVisible && midi_.count > 0) send_.setButtonText ("Export...");
    const bool handEdited = edit && (! undo_.empty() || method_ != Method::attacks);
    dress (perSound_, kitVisible && cutOnePerSound_);
    dress (cut_, edit && method_ == Method::attacks);
    dress (grid_, edit && method_ == Method::grid);
    dress (pauses_, edit && method_ == Method::pauses);
    dress (manual_, edit && method_ == Method::manual);
    auto row = selectionRow();
    for (auto* b : { &undoCut_, &deleteCut_, &tap_, &loop_ })
    {
        b->setVisible (edit);
        b->setBounds (row.removeFromRight (86).reduced (2, 1));
    }
    if (state_ == State::loaded)
    {
        loop_.setVisible (true);
        loop_.setBounds (selectionRow().removeFromRight (150).reduced (2, 1));
    }
    loop_.setButtonText (looping_ ? "Stop" : edit ? "Loop" : "Loop selection");
    dress (loop_, looping_);
    tap_.setEnabled (looping_);
    deleteCut_.setEnabled (selected_ > 0);
    undoCut_.setEnabled (! undo_.empty());
    send_.setVisible (state_ == State::done && midi_.count > 0);
    auto buttons = statusRow().removeFromTop (22);
    if (kitVisible) buttons.removeFromRight (kOpenKitW + 6);
    send_.setBounds (buttons.removeFromRight (102));
    buttons.removeFromRight (kKitBtnGap);
    layers_.setBounds (buttons.removeFromRight (kLayersW));

    //  The refusal's offer obeys the same rule from the other side: it exists
    //  only while the sentence it answers to is on screen, and only when the
    //  engine said this refusal is one a second press can overrule.
    const bool forceVisible = haveFile && ! running && kind_ == Kind::kit
                              && state_ == State::failed && kitForcePieces_ > 0;

    cutAnyway_.setVisible (forceVisible);

    if (forceVisible)
    {
        cutAnyway_.setButtonText ("cut anyway (" + juce::String (kitForcePieces_) + ")");
        cutAnyway_.setTooltip ("Cut it into " + juce::String (kitForcePieces_)
                               + " keys anyway: one cut per equal window across the selection, "
                                 "so the whole span is covered instead of the first few seconds. "
                                 "It replaces the zone table, like any other cut.");
    }

    if (! haveFile)
        return;

    auto fr = fileRow();

    clear_.setBounds (fr.removeFromRight (58).withSizeKeepingCentre (58, 22));
    fr.removeFromRight (osui::metrics::kGap);
    choose_.setBounds (fr.removeFromRight (86).withSizeKeepingCentre (86, 22));

    auto modes = headerRow();
    const bool narrow = modes.getWidth() < 830;
    modes.removeFromLeft (narrow ? 80 : 116);
    transcribe_.setBounds (modes.removeFromRight (narrow ? 116 : 146).reduced (0, 1));
    modes.removeFromRight (6);
    const float scale = juce::jmin (1.0f, modes.getWidth() / 548.0f);
    const auto place = [&] (juce::TextButton& button, int width)
    {
        button.setBounds (modes.removeFromLeft (int (width * scale)).reduced (2, 1));
    };
    place (cut_, 104);
    place (pauses_, 86);
    place (minus_, 36);
    place (grid_, 84);
    place (plus_, 36);
    place (manual_, 82);
    place (perSound_, 120);
    if (scopeVisible)
    {
        fr.removeFromRight (8);
        scopeAll_.setBounds (fr.removeFromRight (kScopeAllW).reduced (0, 1));
        fr.removeFromRight (4);
        scopeSel_.setBounds (fr.removeFromRight (kScopeSelW).reduced (0, 1));
    }
    if (kitVisible)
    {
        auto top = statusRow().removeFromTop (20);
        openKit_.setBounds (top.removeFromRight (kOpenKitW)
                               .withSizeKeepingCentre (kOpenKitW, 20));

        auto bottom = statusRow().removeFromBottom (22);
        baseKey_.setBounds (bottom.removeFromRight (kBaseKeyW)
                                  .withSizeKeepingCentre (kBaseKeyW, 20));
        bottom.removeFromRight (kKitBtnGap);
        fewerHits_.setBounds (bottom.removeFromRight (kFewerHitsW)
                                    .withSizeKeepingCentre (kFewerHitsW, 20));
        bottom.removeFromRight (kKitBtnGap);
        moreHits_.setBounds (bottom.removeFromRight (kMoreHitsW)
                                   .withSizeKeepingCentre (kMoreHitsW, 20));

        //  At the end of the travel each knob says so by going quiet: there is
        //  no sensitivity past 1.0 and none below 0.1, no merge distance below
        //  2 dB (nothing merges) and none above 9 dB (everything does), and a
        //  button that keeps its invitation while doing nothing is the failure
        //  mode this project keeps re-learning.
        moreHits_.setEnabled  (cutOnePerSound_ ? cutMergeDb_ > 2.0f : cutSensitivity_ < 1.0f);
        fewerHits_.setEnabled (cutOnePerSound_ ? cutMergeDb_ < 9.0f : cutSensitivity_ > 0.1f);

        //  Which number these two move depends on what one key holds, so the
        //  label says it. Fixed widths (see kMoreHitsW) are sized for the longer
        //  of the two labels, so the pair does not jump when the mode changes.
        if (handEdited)
        {
            moreHits_.setVisible (false);
            fewerHits_.setVisible (false);
        }
        if (cutOnePerSound_)
        {
            moreHits_.setButtonText ("more sounds");
            fewerHits_.setButtonText ("fewer sounds");
            moreHits_.setTooltip ("Count two hits as one instrument only when they are closer than "
                                  "this, and cut again: more keys, more nuance, less overlap");
            fewerHits_.setTooltip ("Count more distant hits as the same instrument and cut again: "
                                   "fewer keys, each one a longer sound");
        }
        else
        {
            moreHits_.setButtonText ("More cuts");
            fewerHits_.setButtonText ("Fewer cuts");
            moreHits_.setTooltip ("Lower the detector's threshold and cut again: quieter "
                                  "transients start counting as hits");
            fewerHits_.setTooltip ("Raise the detector's threshold and cut again: the quiet "
                                   "pieces between the obvious hits stop counting");
        }

        //  The label is the action, not the state: "start at C2" while the kit
        //  starts at C1. Pressing it is what moves the start.
        baseKey_.setButtonText (cutFirstKey_ == 36 ? "start at C2" : "start at C1");
    }

    if (forceVisible)
    {
        auto bottom = statusRow().removeFromBottom (22);
        cutAnyway_.setBounds (bottom.removeFromRight (kCutAnywayW)
                                    .withSizeKeepingCentre (kCutAnywayW, 20));
    }
}

// ---- geometry --------------------------------------------------------------

double TranscribePage::currentBpm() const
{
    const double host = proc_.uiBpm();
    return host > 1.0 ? host : juce::jmax (20.0, proc_.internalBpm());
}

double TranscribePage::barsSeconds() const
{
    //  64 bars of 4/4 at the current tempo.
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
       #if JUCE_LINUX
        "Choose audio to slice",
       #else
        "Choose audio to slice or transcribe",
       #endif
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
    if (state_ == State::running) return false;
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

    if (total <= 1 || total > 0x7fffffff)
    {
        state_ = State::empty;
        message_ = "Empty or oversized file. Choose a shorter audio clip.";
        resized();
        repaint();
        return false;
    }

    const int channels = juce::jmax (1, (int) reader->numChannels);
    double midEnergy = 0, leftEnergy = 0;

    //  Read in blocks and mix down as we go, rather than allocating the whole
    //  file as float and then a second copy for the mono sum. A three-minute
    //  stereo track is 64 MB that way and 32 MB this way.
    constexpr int kBlock = 1 << 16;

    juce::AudioBuffer<float> block (channels, kBlock);

    pcm_.assign ((size_t) total, 0.0f);
    peaksLo_.assign (kPeaks, 0.0f);
    peaksHi_.assign (kPeaks, 0.0f);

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

        // Accumulate the display envelope before the model's mono mix.
        // A polarity change in a single word must not hide it on the waveform.
        for (int i = 0; i < n;)
        {
            const auto bucket = (size_t) ((pos + i) * kPeaks / total);
            const auto limit = (juce::int64) (((bucket + 1) * total + kPeaks - 1) / kPeaks);
            const int next = (int) juce::jmin ((juce::int64) n, limit - pos);
            for (int ch = 0; ch < juce::jmin (2, channels); ++ch)
            {
                const auto range = block.findMinMax (ch, i, next - i);
                peaksLo_[bucket] = juce::jmin (peaksLo_[bucket], range.getStart());
                peaksHi_[bucket] = juce::jmax (peaksHi_[bucket], range.getEnd());
            }
            i = next;
        }
        if (channels == 2)
            for (int i = 0; i < n; ++i)
            {
                const double mid = pcm_[(size_t) pos + (size_t) i] * 0.5;
                const double left = block.getSample (0, i);
                midEnergy += mid * mid;
                leftEnergy += left * left;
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

    // Avoid an empty waveform and silent source audition on inverted stereo.
    if (channels == 2 && midEnergy < 0.01 * leftEnergy)
    {
        for (juce::int64 start = 0; start < total; start += kBlock)
        {
            const int n = (int) juce::jmin ((juce::int64) kBlock, total - start);
            if (! reader->read (&block, 0, n, start, true, true))
            {
                clearFile();
                message_ = "Could not read " + f.getFileName();
                return false;
            }
            std::copy_n (block.getReadPointer (0), n, pcm_.data() + start);
        }
    }
    file_    = f;
    rate_    = sr;
    seconds_ = (double) total / sr;

    finishPeaks();
    resetSelection();

    state_ = State::loaded;
    message_.clear();
    notesPlaced_ = 0;
    notesDropped_ = 0;
    rangeText_.clear();
    elapsedMs_ = 0.0;
    kind_ = Kind::roll;
    kitPieces_ = kitFirstKey_ = kitLastKey_ = kitDropped_ = 0;
    kitOnsets_ = 0;
    kitSounds_ = kitFolded_ = 0;
    kitMs_ = 0.0;
    kitDetail_.clear();

    //  Another file, another answer: the scope and the two knobs describe the
    //  material they were chosen for. Kept across a re-cut, reset here.
    //
    cutOnePerSound_ = false;
    cutWholeFile_   = false;
    cutFirstKey_    = 36;
    cutSensitivity_ = 0.4f;
    cutMergeDb_     = 4.5f;

    resized();
    repaint();
    return true;
}

void TranscribePage::clearFile()
{
    stopAudition();

    discardDraft();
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
    kitPieces_ = kitFirstKey_ = kitLastKey_ = kitDropped_ = 0;
    kitMs_ = 0.0;
    kitDetail_.clear();
    cutWholeFile_   = false;
    cutFirstKey_    = 36;
    cutSensitivity_ = 0.4f;

    resized();
    repaint();
}

void TranscribePage::finishPeaks()
{
    const auto peak = juce::jmax (*std::max_element (peaksHi_.begin(), peaksHi_.end()),
                                 -*std::min_element (peaksLo_.begin(), peaksLo_.end()));
    const float scale = 1.0f / juce::jmax (0.125f, peak);
    for (int i = 0; i < kPeaks; ++i)
    {
        peaksLo_[(size_t) i] *= scale;
        peaksHi_[(size_t) i] *= scale;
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

    float* mono = pcm_.data() + from;
    juce::AudioBuffer<float> segment (&mono, 1, to - from);
    clipPreview_ = proc_.startWavePreview (segment, juce::roundToInt (rate_));
    if (! clipPreview_) return;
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
    if (proc_.ownsWavePreview (clipPreview_)) proc_.stopSamplePreview();
    if (looping_)
    {
        looping_ = false;
        stopTimer();
        resized();
        repaint();
    }
    clipPreview_ = 0;
    if (! auditioning_)
        return;

    osui::moddrag::trace ("transcribe audition stop");


    auditioning_ = false;

    if (state_ != State::running)
        stopTimer();

    repaint();
}

// ---- transcription ---------------------------------------------------------

// Marker history belongs to this selection, never to the sample bank.
bool TranscribePage::editable() const
{
    return state_ == State::done && kind_ == Kind::kit && ! cutOnePerSound_
        && ! applied_ && kit_.rate > 0 && kit_.sourceAudio.getNumSamples() > 1
        && ! kit_.starts.empty();
}

void TranscribePage::focusDraft()
{
    if (isShowing() && getPeer() != nullptr) grabKeyboardFocus();
}

void TranscribePage::Pad::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto r = getLocalBounds().reduced (2, 0).toFloat();
    const auto accent = juce::Colour (kAccentFilter.base);
    const auto ink = juce::Colour (kHeadingText);
    const bool available = isEnabled();
    const bool lit = active;
    g.setColour (lit ? accent.withAlpha (down ? 0.33f : 0.22f) : ink.withAlpha (over && available ? 0.15f : available ? 0.075f : 0.025f));
    g.fillRoundedRectangle (r, 5);
    if (lit)
    {
        g.setColour (accent);
        g.drawRoundedRectangle (r.reduced (0.8f), 4.5f, 1.5f);
    }
    g.setColour (ink.withAlpha (available ? 1.0f : 0.30f));
    g.setFont (osui::labelFont (16.0f));
    auto row = r.toNearestInt().reduced (5, 0);
    g.drawText (juce::String ("ASDFGHJKL").substring (index % 9, index % 9 + 1),
                row.removeFromLeft (row.getWidth() / 2), juce::Justification::centred);
    if (available)
    {
        g.setFont (osui::labelFont (14.0f));
        g.drawText (juce::String (index + 1), row, juce::Justification::centred);
    }
}

void TranscribePage::layoutPads()
{
    auto row = actionRow();
    const bool show = editable();
    back_.setVisible (show && kitPieces_ > 9);
    next_.setVisible (show && kitPieces_ > 9);
    back_.setEnabled (bank_ > 0);
    next_.setEnabled (bank_ + 9 < kitPieces_);
    if (kitPieces_ > 9)
    {
        back_.setBounds (row.removeFromLeft (38).reduced (2, 0));
        next_.setBounds (row.removeFromRight (38).reduced (2, 0));
    }
    for (int i = 0; i < 9; ++i)
    {
        auto& key = pads_[i];
        key.setVisible (show);
        if (! show) continue;
        key.index = bank_ + i;
        key.active = key.index == selected_;
        key.setBounds (row.removeFromLeft (row.getWidth() / (9 - i)));
        key.setEnabled (key.index < kitPieces_);
        key.setName ("Slice " + juce::String (key.index + 1));
        key.setTooltip (key.isEnabled() ? "Play slice " + juce::String (key.index + 1) + "   "
                        + keyName (kitFirstKey_ + key.index) : juce::String());
        key.repaint();
    }
}

void TranscribePage::changeBank (int direction)
{
    if (! editable() || moving_ >= 0) return;
    bank_ = juce::jlimit (0, 9 * ((kitPieces_ - 1) / 9), bank_ + 9 * direction);
    layoutPads();
    focusDraft();
    repaint();
}

bool TranscribePage::confirmSwitch (const juce::String& target)
{
    if (! editable() || (undo_.empty() && method_ == Method::attacks)) return true;
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (pending_ == target && now <= confirmUntil_ && hint_.startsWith ("Click again"))
    {
        pending_.clear();
        return true;
    }
    pending_ = target;
    confirmUntil_ = now + 4000.0;
    hint_ = "Click again to replace cuts with " + target;
    repaint();
    return false;
}

// A phrase is a stretch of sound separated by quiet. Use channel energy
// before downmix so a wide or polarity-inverted take does not look silent.
std::vector<int> TranscribePage::phraseCuts (const juce::AudioBuffer<float>& source, int rate)
{
    std::vector<int> points { 0 };
    const int n = source.getNumSamples(), step = juce::jmax (1, juce::roundToInt (0.005 * rate));
    std::vector<float> levels;
    levels.reserve ((size_t) (n / step + 1));
    for (int a = 0; a < n; a += step)
    {
        float level = 0.0f;
        for (int ch = 0; ch < source.getNumChannels(); ++ch)
            level = juce::jmax (level, source.getRMSLevel (ch, a, juce::jmin (n - a, step)));
        levels.push_back (level);
    }
    if (levels.size() < 24) return points;
    auto sorted = levels;
    const auto p = sorted.begin() + (std::ptrdiff_t) (sorted.size() * 95 / 100);
    std::nth_element (sorted.begin(), p, sorted.end());
    const float ref = juce::jmax (*p, *std::max_element (sorted.begin(), sorted.end()) * 0.08f);
    if (ref < 1.0e-6f) return points;
    const float quiet = ref * 0.032f, open = ref * 0.065f;
    int gap = 0;
    bool heard = false;
    for (int i = 0; i + 3 < (int) levels.size(); ++i)
    {
        if (levels[(size_t) i] < quiet) { ++gap; continue; }
        if (levels[(size_t) i] < open) continue;
        // Require at least 3 of 4 active frames to ignore an isolated click.
        int active = 0;
        for (int j = 0; j < 4; ++j) active += levels[(size_t) (i + j)] >= open;
        if (active < 3) continue;
        // Backtrack to the quiet edge of a soft consonant. Stop at a true
        // quiet frame, with a 60 ms bound on the extra lead-in.
        int first = i;
        while (first > 0 && i - first < 12 && levels[(size_t) (first - 1)] >= ref * 0.008f) --first;
        const int at = (first - 3) * step;
        if (heard && gap >= 20 && at - points.back() >= rate / 8 && n - at >= rate / 25)
        {
            points.push_back (at);
            if (points.size() > 64) break;
        }
        heard = true;
        gap = 0;
    }
    return points;
}


void TranscribePage::manualDraft()
{
    splitSelection (Method::manual, divisions_);
}

void TranscribePage::splitSelection (Method kind, int count)
{
    if (state_ == State::running || ! file_.existsAsFile() || moving_ >= 0 || count < 2 || count > 64) return;
    const bool whole = cutWholeFile_ && scopeWholeAvailable();
    const double start = whole ? 0 : selStart_;
    const double span = whole ? seconds_ : selEnd_ - start;
    if (span > 120.0 || span < 0.008)
    {
        hint_ = "Select 8 ms to 120 seconds";
        repaint();
        return;
    }
    const auto from = (juce::int64) std::llround (start * rate_);
    const int n = (int) (std::llround ((start + span) * rate_) - from);
    const int rate = juce::roundToInt (rate_);
    if (n < 8 || (kind == Method::grid && n / count < juce::jmax (8, juce::roundToInt (rate * 0.008))))
    {
        hint_ = "Try fewer slices. Minimum length is 8 ms.";
        repaint();
        return;
    }
    const bool reuse = editable() && kit_.rate == rate && kit_.sourceAudio.getNumSamples() == n
                       && std::abs (kitStart_ - start) * rate < 0.5;
    juce::AudioBuffer<float> source;
    if (! reuse)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (file_));
        if (! reader || reader->sampleRate != rate_ || reader->lengthInSamples != (juce::int64) pcm_.size()
            || reader->numChannels == 0 || reader->numChannels > 2)
        {
            hint_ = "Reload a mono or stereo clip";
            repaint();
            return;
        }
        source.setSize ((int) reader->numChannels, n);
        if (! reader->read (&source, 0, n, from, true, true))
        {
            hint_ = "Read failed. Draft kept";
            repaint();
            return;
        }
    }
    std::vector<int> points { 0 };
    if (kind == Method::grid)
        for (int i = 1; i < count; ++i)
            points.push_back ((int) (((juce::int64) i * n + count / 2) / count));
    if (kind == Method::pauses)
    {
        points = phraseCuts (reuse ? kit_.sourceAudio : source, rate);
        if (points.size() < 2 || points.size() > 64)
        {
            hint_ = points.size() < 2 ? "No clear gaps. Try Grid or Manual." : "Over 64 phrases. Select a shorter part.";
            repaint();
            return;
        }
    }
    if (reuse)
    {
        stopAudition();
        if (method_ != kind || points != kit_.starts || sourceEnd_ != n)
        {
            remember();
            method_ = kind;
            divisions_ = count;
            sourceEnd_ = n;
            selected_ = 0;
            kit_.starts = std::move (points);
            rebuildDraft (undo_.back().points);
        }
        hint_.clear();
        pending_.clear();
        focusDraft();
        repaint();
        return;
    }
    if (editable() && ! confirmSwitch ("New selection")) return;
    stopAudition();
    discardDraft();
    kind_ = Kind::kit;
    state_ = State::done;
    cutOnePerSound_ = false;
    kitStart_ = start;
    kit_.rate = juce::roundToInt (rate_);
    kit_.firstKey = cutFirstKey_;
    kit_.label = file_.getFileNameWithoutExtension();
    kit_.source = file_;
    kit_.sourceAudio = std::move (source);
    kit_.starts = std::move (points);
    divisions_ = count;
    method_ = kind;
    kitForced_ = false;
    kitMs_ = 0;
    kitDropped_ = kitOnsets_ = kitSounds_ = kitFolded_ = 0;
    midiBpm_ = currentBpm();
    rebuildDraft();
    focusDraft();
}

int TranscribePage::endOf (int i) const
{
    return i + 1 < (int) kit_.starts.size() ? kit_.starts[(size_t) i + 1] : sourceEnd_;
}

void TranscribePage::refreshSequence()
{
    cancelReplace();
    kitNotice_.clear();
    ++draftVersion_;
    midi_.reset();
    if (cutOnePerSound_ || kit_.rate <= 0) return;
    const double ticks = midiBpm_ * errasynth::NotePattern::kPpq / 60.0 / kit_.rate;
    midi_.length = 1;
    for (size_t i = 0; i < kit_.clips.size(); ++i)
    {
        errasynth::Note note;
        note.pitch = kit_.firstKey + (int) i;
        note.velocity = 1.0f;
        note.start = juce::roundToInt (kit_.starts[i] * ticks);
        const int end = juce::roundToInt ((kit_.starts[i] + kit_.clips[i].getNumSamples()) * ticks);
        if (end > errasynth::NotePattern::kMaxTicks || end <= note.start)
        {
            midi_.reset();
            return;
        }
        note.length = end - note.start;
        midi_.place (note);
        midi_.length = juce::jmax (midi_.length, end);
    }
}

void TranscribePage::rebuildDraft (const std::vector<int>& previous)
{
    if (sourceEnd_ == 0) sourceEnd_ = kit_.sourceAudio.getNumSamples();
    kitPieces_ = (int) kit_.starts.size();
    kitFirstKey_ = kit_.firstKey;
    kitLastKey_ = kitFirstKey_ + kitPieces_ - 1;
    selected_ = juce::jlimit (0, kitPieces_ - 1, selected_);
    bank_ = (selected_ / 9) * 9;
    const auto& source = kit_.sourceAudio;
    // Reuse unchanged slices. A shrinking tail must not retain the allocation
    // for the full selection at each successive tap.
    auto old = std::move (kit_.clips);
    kit_.clips.resize (kit_.starts.size());
    for (int i = 0; i < kitPieces_; ++i)
    {
        const int a = kit_.starts[(size_t) i], n = endOf (i) - a;
        auto& clip = kit_.clips[(size_t) i];
        const auto match = std::lower_bound (previous.begin(), previous.end(), a);
        if (match != previous.end() && *match == a)
        {
            const auto index = (size_t) (match - previous.begin());
            if (index < old.size() && old[index].getNumSamples() == n)
            {
                clip = std::move (old[index]);
                continue;
            }
        }
        clip.setSize (juce::jmin (2, source.getNumChannels()), n);
        for (int ch = 0; ch < clip.getNumChannels(); ++ch)
            clip.copyFrom (ch, 0, source, ch, a, n);
        const int in = juce::jmin (n / 4, juce::roundToInt (kit_.rate * 0.001));
        const int out = juce::jmin (n / 4, juce::roundToInt (kit_.rate * 0.006));
        if (in > 0) clip.applyGainRamp (0, in, 0.0f, 1.0f);
        if (out > 0) clip.applyGainRamp (n - out, out, 1.0f, 0.0f);
    }
    refreshSequence();
    resized();
    repaint();
}

void TranscribePage::remember()
{
    if (undo_.size() >= 64) undo_.erase (undo_.begin());
    undo_.push_back ({ kit_.starts, selected_, sourceEnd_, divisions_, method_ });
    pending_.clear();
    method_ = Method::manual;
    hint_.clear();
}

void TranscribePage::undoCut()
{
    if (! editable() || undo_.empty() || moving_ >= 0) return;
    stopAudition();
    const auto previous = std::move (kit_.starts);
    kit_.starts = std::move (undo_.back().points);
    selected_ = undo_.back().selection;
    method_ = undo_.back().method;
    divisions_ = undo_.back().divisions;
    sourceEnd_ = undo_.back().end;
    pending_.clear();
    undo_.pop_back();
    hint_ = "Cut undone";
    rebuildDraft (previous);
    focusDraft();
}

void TranscribePage::eraseCut()
{
    if (! editable() || selected_ <= 0 || moving_ >= 0) return;
    stopAudition();
    remember();
    kit_.starts.erase (kit_.starts.begin() + selected_);
    --selected_;
    rebuildDraft (undo_.back().points);
    focusDraft();
}

int TranscribePage::minSpan() const
{
    return juce::jmax (8, juce::roundToInt (kit_.rate * 0.008));
}

void TranscribePage::addCut (int at)
{
    if (! editable() || moving_ >= 0) return;
    const auto it = std::lower_bound (kit_.starts.begin(), kit_.starts.end(), at);
    const int index = (int) (it - kit_.starts.begin());
    if (kit_.starts.size() >= 64 || kitLastKey_ >= 127)
        hint_ = "Key limit reached";
    else if (! index || at - kit_.starts[(size_t) index - 1] < minSpan()
             || endOf (index - 1) - at < minSpan())
        hint_ = "Leave at least 8 ms";
    else
    {
        remember();
        kit_.starts.insert (it, at);
        selected_ = index;
        rebuildDraft (undo_.back().points);
        if (! looping_) auditionSlice (index);
    }
    repaint();
}

void TranscribePage::auditionSlice (int index)
{
    if (index < 0 || index >= (int) kit_.clips.size()) return;
    stopAudition();
    selected_ = index;
    bank_ = (index / 9) * 9;
    pending_.clear();
    hint_.clear();
    clipPreview_ = proc_.startWavePreview (kit_.clips[(size_t) index], kit_.rate);
    if (clipPreview_ == 0) hint_ = "Audio unavailable";
    resized();
    repaint();
}

void TranscribePage::toggleLoop()
{
    if (! editable() || moving_ >= 0) return;
    const bool stop = looping_;
    stopAudition();
    if (! stop)
    {
        // Play on the source clock, not the GUI timer or the host grid.
        auto& audio = kit_.sourceAudio;
        juce::AudioBuffer<float> span (audio.getArrayOfWritePointers(),
            juce::jmin (2, audio.getNumChannels()), sourceEnd_);
        clipPreview_ = proc_.startSlicePreview (span, kit_.rate, true);
        looping_ = clipPreview_ != 0;
        if (looping_) startTimerHz (30);
        else hint_ = "Audio unavailable";
    }
    resized();
    focusDraft();
    repaint();
}

void TranscribePage::tapCut()
{
    if (! looping_ || ! proc_.ownsWavePreview (clipPreview_)) return;
    const auto phase = proc_.samplePreviewPhase();
    if (phase >= 0) addCut (juce::roundToInt (phase * sourceEnd_));
    focusDraft();
}

bool TranscribePage::keyPressed (const juce::KeyPress& key)
{
    if (replace_ && replace_->isVisible()) return replace_->keyPressed (key);
    if (! editable() || moving_ >= 0) return false;
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    if (mods.isCommandDown() && ! mods.isShiftDown() && ! mods.isAltDown() && code == 'Z')
    {
        undoCut(); // never pass a draft undo through to the project's undo stack
        return true;
    }
    if (mods.isAnyModifierKeyDown()) return false;
    if (code == '[' || code == ']') { changeBank (code == '[' ? -1 : 1); return true; }
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey) eraseCut();
    else if (code == juce::KeyPress::escapeKey) stopAudition();
    else if (code == 'T' && looping_) tapCut();
    else if (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey)
    {
        if (selected_ > 0)
        {
            const int step = juce::jmax (1, juce::roundToInt (kit_.rate * 0.001));
            const int at = kit_.starts[(size_t) selected_] + (code == juce::KeyPress::leftKey ? -step : step);
            if (at >= kit_.starts[(size_t) selected_ - 1] + minSpan() && at <= endOf (selected_) - minSpan())
            {
                remember();
                kit_.starts[(size_t) selected_] = at;
                rebuildDraft (undo_.back().points);
                auditionSlice (selected_);
            }
        }
    }
    else
    {
        const int index = juce::String ("ASDFGHJKL").indexOfChar ((juce::juce_wchar) code);
        if (index < 0 || bank_ + index >= kitPieces_) return false;
        auditionSlice (bank_ + index);
    }
    return true;
}

void TranscribePage::visibilityChanged()
{
    if (isShowing()) checkAppliedBank();
    else
    {
        cancelReplace();
        stopAudition();
        moving_ = -1;
        grab_ = Grab::none;
    }
}



void TranscribePage::discardDraft()
{
    cancelReplace();
    kitNotice_.clear();
    stopAudition();
    ++draftVersion_;
    undo_.clear();
    sourceEnd_ = selected_ = bank_ = 0;
    method_ = Method::attacks;
    pending_.clear();
    moving_ = -1;
    hint_.clear();
    kit_ = {};
    send_.setButtonText ("MIDI...");
    midi_.reset();
    applied_ = false;
    if (state_ == State::done || state_ == State::failed) state_ = State::loaded;
    resized();
    repaint();
}

// Export the exact faded clips and matching key numbers without touching SAMPLE.
// Build beside the target and rename only after the complete archive is flushed.
bool TranscribePage::saveBundle (const juce::File& target, errasynth::exportfile::Policy mode) const
{
    if (! target.hasFileExtension ("zip") || kind_ != Kind::kit || midi_.count <= 0
        || midi_.count != (int) kit_.clips.size() || kit_.rate <= 0)
        return false;
    using errasynth::exportfile::Policy;
    if (target.isDirectory() || (mode == Policy::createNew && target.exists())) return false;
    if (! target.exists()) mode = Policy::createNew;
    juce::TemporaryFile archive (target);
    juce::TemporaryFile notes (target.getSiblingFile ("groove.mid"));
    juce::String reason;
    if (! errasynth::writePatternMidi (midi_, notes.getFile(), reason)) return false;
    std::vector<std::unique_ptr<juce::TemporaryFile>> waves;
    juce::ZipFile::Builder builder;
    builder.addFile (notes.getFile(), 0, "Groove.mid");
    for (size_t i = 0; i < kit_.clips.size(); ++i)
    {
        const auto& clip = kit_.clips[i];
        const auto name = "Key-" + juce::String (kit_.firstKey + (int) i) + ".wav";
        auto temp = std::make_unique<juce::TemporaryFile> (target.getSiblingFile (name));
        if (! sampleedit::writeWav (temp->getFile(), clip, kit_.rate, 24, Policy::createNew))
            return false;
        builder.addFile (temp->getFile(), 0, name);
        waves.push_back (std::move (temp));
    }
    auto output = archive.getFile().createOutputStream();
    if (! output || ! output->openedOk() || ! builder.writeToStream (*output, nullptr)) return false;
    output->flush();
    if (output->getStatus().failed()) return false;
    output.reset();
    {
        const juce::ZipFile check (archive.getFile());
        if (check.getNumEntries() != 1 + midi_.count || check.getEntry ("Groove.mid") == nullptr)
            return false;
    }
    return errasynth::exportfile::commit (archive.getFile(), target, mode);
}

void TranscribePage::sendMidi()
{
    if (midi_.count == 0 || state_ != State::done) return;
    auto copy = std::make_shared<errasynth::NotePattern> (midi_);
    const auto bpm = midiBpm_;
    juce::PopupMenu menu;
    menu.addSectionHeader ("Draft at " + juce::String (bpm, 2) + " BPM");
    const auto revision = proc_.notePatternRevision();
    const auto history = proc_.patternHistoryRevision();
    const auto epoch = proc_.previewEditEpoch();
    const auto& roll = proc_.notePattern();
    const bool empty = roll.count == 0 && roll.wheel.count == 0;
    const bool inTime = std::abs (currentBpm() - bpm) < 0.01;
    menu.addItem (1, ! empty ? (roll.count ? "PROJECT already has notes" : "PROJECT already has CC1")
                             : ! inTime ? "Match the PROJECT tempo first" : "Send to empty ROLL / PROJECT",
                  empty && inTime);
    menu.addItem (2, "Save MIDI...");
    const auto version = draftVersion_;
    if (kind_ == Kind::kit) menu.addItem (3, "Save slices + MIDI (.zip)...");
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&send_),
        [safe = juce::Component::SafePointer<TranscribePage> (this), copy, bpm, version, revision, history, epoch] (int id)
        {
            if (! safe || ! id || version != safe->draftVersion_ || safe->state_ != State::done || ! (safe->midi_ == *copy)) return;
            if (id == 1)
            {
                auto& pat = safe->proc_.notePattern();
                // A popup can outlive an edit, an undo or a preset change.
                // CC1 alone is authored data even when there are no notes.
                if (pat.count || pat.wheel.count || revision != safe->proc_.notePatternRevision()
                    || history != safe->proc_.patternHistoryRevision() || epoch != safe->proc_.previewEditEpoch()
                    || ! (std::abs (safe->currentBpm() - bpm) < 0.01))
                {
                    safe->hint_ = "PROJECT or tempo changed. Open Export again.";
                    safe->repaint();
                    return;
                }
                pat = *copy;
                safe->proc_.notePatternChanged();
                safe->send_.setButtonText ("Sent / MIDI");
                return;
            }
            const bool pack = id == 3;
            const auto target = errasynth::patternMidiFile (ErraSynthAudioProcessor::generatedMidiDir());
            safe->chooser_ = std::make_unique<juce::FileChooser> (pack ? "Save kit" : "Save MIDI",
                pack ? target.withFileExtension ("zip") : target, pack ? "*.zip" : "*.mid;*.midi");
            safe->chooser_->launchAsync (juce::FileBrowserComponent::saveMode
                                      | juce::FileBrowserComponent::canSelectFiles,
                [safe, copy, pack, version] (const juce::FileChooser& fc)
                {
                    if (! safe || safe->chooser_.get() != &fc || version != safe->draftVersion_) return;
                    auto file = fc.getResult();
                    if (file == juce::File()) return;
                    confirmExport (*safe, file, pack ? "zip" : "mid;midi",
                        [safe, copy, pack, version, file, chooser = &fc] (auto mode) mutable
                        {
                            if (! safe || safe->chooser_.get() != chooser || version != safe->draftVersion_) return;
                            juce::String reason;
                            const bool ok = pack ? safe->saveBundle (file, mode)
                                                 : errasynth::saveSelectedMidi (*copy, file, reason, mode);
                            safe->hint_ = ok ? "Saved " + file.getFileName()
                                             : reason.isNotEmpty() ? reason : "Save failed. Check file extension and permissions.";
                            safe->repaint();
                        });
                });
        });
}

void TranscribePage::beginTranscribe()
{
    osui::moddrag::trace ("transcribe begin  state " + juce::String ((int) state_)
                          + "  file " + file_.getFileName()
                          + "  sel " + juce::String (selStart_, 2) + "-" + juce::String (selEnd_, 2));

    if (state_ == State::running || ! file_.existsAsFile())
        return;

   #if JUCE_LINUX
    // This build has no native ORT loader. Preserve any draft or sliced kit.
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Melody to MIDI",
        "This build has no ONNX runtime. Use Transients to slice audio without transcription.",
        "OK", this);
   #else
    stopAudition();

    discardDraft();
    kind_ = Kind::roll;
    if (ostr::modelFile (ostr::kBasicPitchModel).empty())
    {
        state_ = State::failed;
        message_ = "Missing models/basic_pitch.onnx. Audio slicing still works.";
        resized();
        repaint();
        return;
    }
    midiBpm_ = currentBpm();
    ostr::EngineParams params;
    params.bpm              = midiBpm_;
    params.startSeconds     = selStart_;
    params.maxSourceSeconds = juce::jmax (kMinSelection, selEnd_ - selStart_);
    params.mergeHarmonics   = true;

    state_ = State::running;
    message_.clear();
    jobStartedAt_ = juce::Time::getMillisecondCounterHiRes();

    //  Which exit is running, recorded before it runs. finishJob only sets the
    //  state, so a page that had cut a kit and then transcribed would keep
    //  kind_ == kit and draw the previous cut's hit count over this run's notes.
    kind_ = Kind::roll;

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
   #endif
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

    // Keep the result local until an explicit send.
    auto& pattern = midi_;
    pattern.reset();
    pattern.length = 1;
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

    //  The notes are placed at the material's own seconds, which can easily run
    //  past a fresh pattern's four bars - so the pattern has to be told how long
    //  it just became. Without this the tail is drawn and then dropped by
    //  normalise() on the next save-and-reopen; see NotePattern::growToFitNotes.
    pattern.growToFitNotes();



    notesPlaced_  = (int) notes.size() - droppedFull;
    notesDropped_ = result.droppedOver + result.droppedFull + droppedFull;
    rangeText_    = noteName (lo) + "-" + noteName (hi);

    state_ = State::done;

    resized();
    repaint();
}

// ---- cutting ---------------------------------------------------------------

bool TranscribePage::scopeWholeAvailable() const
{
    //  Only when the two answers differ. maxSelectionSeconds() is min(file,
    //  roll), so this is "the file is longer than the roll can hold" spelled
    //  without recomputing both.
    return seconds_ > barsSeconds() + 0.05;
}

void TranscribePage::beginCut (bool force)
{
    osui::moddrag::trace ("transcribe cut    state " + juce::String ((int) state_)
                          + "  file " + file_.getFileName()
                          + "  sel " + juce::String (selStart_, 2) + "-" + juce::String (selEnd_, 2)
                          + "  whole " + juce::String ((int) cutWholeFile_)
                          + "  from " + juce::String (cutFirstKey_)
                          + "  sens " + juce::String (cutSensitivity_, 2)
                          + "  sound " + juce::String ((int) cutOnePerSound_)
                          + "  merge " + juce::String (cutMergeDb_, 1)
                          + "  force " + juce::String ((int) force));

    if (state_ == State::running || ! file_.existsAsFile())
        return;

    //  The audition goes first: the preview player holds the segment buffer and
    //  the cut is about to replace what the sample oscillator plays, so leaving
    //  one running over the other makes the first key of the new kit arrive as
    //  a piece of the old selection.
    stopAudition();

    discardDraft();
    kind_ = Kind::kit;

    //  Running first, then the work one turn later. The row has to say
    //  "Cutting" before anything blocks, otherwise the press lands on a page
    //  that looks unchanged - and on the whole-file scope that silence lasts
    //  430 ms, which is long enough to press the button again.
    state_ = State::running;
    message_.clear();
    kitDetail_.clear();
    kitForcePieces_ = 0;      //  the previous refusal's offer dies with it
    jobStartedAt_ = juce::Time::getMillisecondCounterHiRes();

    startTimerHz (20);
    resized();
    repaint();

    juce::Component::SafePointer<TranscribePage> safe (this);

    juce::Timer::callAfterDelay (16, [safe, force]
    {
        if (safe != nullptr)
            safe->runCut (force);
    });
}

void TranscribePage::runCut (bool force)
{
    //  A page that was cleared, reloaded or torn down between the press and
    //  this call has nothing to cut: the file it was going to read is gone and
    //  the row it would write to belongs to another result.
    if (state_ != State::running) return;
    if (! file_.existsAsFile())
    {
        stopTimer();
        state_ = State::failed;
        message_ = "Source file unavailable. Choose audio again.";
        resized();
        repaint();
        return;
    }

    const bool   whole = cutWholeFile_ && scopeWholeAvailable();
    const double start = whole ? 0.0 : selStart_;
    const double span  = whole ? seconds_ : juce::jmax (kMinSelection, selEnd_ - selStart_);

    osui::moddrag::trace ("transcribe cut    run from "
                          + juce::String (start, 2) + " s + " + juce::String (span, 2) + " s");

    //  firstKey 36 is C1 in the zone table's spelling, which leaves the octave
    //  under the kit for the user's own zones; 64 keys is the roll's own span,
    //  so a kit never needs a key the same performance could not play. The
    //  control port's defaults are the same numbers, so the two doors to this
    //  cut produce the same table.
    kitStart_ = start;
    const auto report = proc_.sliceFileSpanToKit (file_, start, span,
                                                  file_.getFileNameWithoutExtension(),
                                                  cutFirstKey_, 64, cutSensitivity_, force,
                                                  cutOnePerSound_, cutMergeDb_, &kit_);

    finishCut (report);
}

void TranscribePage::nudge (bool more)
{
    //  "Per sound" counts sounds, so the knob behind it is how far apart two hits
    //  may be and still be one instrument: tighten and the grouping finds more,
    //  loosen and it finds fewer. Sensitivity is deliberately untouched - it
    //  decides which hits exist at all, and in this mode the user is not counting
    //  hits.
    if (cutOnePerSound_)
    {
        cutMergeDb_ = juce::jlimit (2.0f, 9.0f, cutMergeDb_ + (more ? -1.0f : 1.0f));
        recut (0, 0.0f);
        return;
    }

    recut (0, more ? 0.15f : -0.15f);
}

void TranscribePage::recut (int firstKeyShift, float sensitivityShift)
{
    cutFirstKey_    = juce::jlimit (12, 96, cutFirstKey_ + firstKeyShift);
    cutSensitivity_ = juce::jlimit (0.1f, 1.0f, cutSensitivity_ + sensitivityShift);

    //  A re-cut keeps the decision the last one was made under: these three
    //  buttons tune a result, they do not re-open the question of whether the
    //  material was a kit. Without this, "Fewer cuts" on a forced kit would
    //  refuse - the density barely moves - and the user would have to press
    //  "cut anyway" again for every nudge. If the new sensitivity does bring the
    //  material under the guard, the flag is simply never consulted.
    beginCut (kitForced_);
}

void TranscribePage::finishCut (const ErraSynthAudioProcessor::SliceKitReport& report)
{
    stopTimer();

    kitMs_ = report.milliseconds;

    //  What the engine actually handed back. A refusal's two lines are built
    //  here from these fields, so when the row says something other than what
    //  the slicer said, this is the line that separates "the engine split it
    //  differently" from "the page drew it wrongly".
    osui::moddrag::trace ("transcribe cut    result ok " + juce::String ((int) report.ok)
                          + "  pieces " + juce::String (report.pieces)
                          + "  ms " + juce::String (report.milliseconds, 1)
                          + "  forcePieces " + juce::String (report.forcePieces)
                          + "  forced " + juce::String ((int) report.forced)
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

        //  Whether this refusal can be overruled. The engine answers with the
        //  count a forced cut would produce, which is zero for every refusal
        //  that is not the density guard - "no transients found" is not an
        //  opinion, and a button that pressed it would produce nothing.
        kitForcePieces_ = report.forcePieces;
        kitOnsets_ = report.onsetsFound;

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

    midiBpm_ = currentBpm();
    kitPieces_   = report.pieces;
    kitFirstKey_ = report.firstKey;
    kitLastKey_  = report.lastKey;
    kitDropped_  = report.droppedOver;
    kitOnsets_   = report.onsetsFound;
    kitSounds_   = report.sounds;
    kitFolded_   = report.foldedHits;
    kitForced_   = report.forced;
    kitForcePieces_ = 0;
    kitDetail_.clear();

    state_ = State::done;
    message_ = report.message;
    if (editable())
    {
        // Keep the exact selected downbeat and any leading rest. Do not
        // extend the last key across discarded hits beyond the 64-key limit.
        sourceEnd_ = kit_.starts.back() + kit_.clips.back().getNumSamples();
        kit_.starts.front() = 0;
        rebuildDraft();
        focusDraft();
    }

    resized();
    repaint();
}

// ---- mouse -----------------------------------------------------------------

void TranscribePage::mouseDown (const juce::MouseEvent& e)
{
    osui::moddrag::trace ("transcribe press  at " + juce::String (e.position.x, 1)
                          + "," + juce::String (e.position.y, 1)
                          + "  state " + juce::String ((int) state_)
                          + "  wave " + waveArea().toString()
                          + "  sel " + juce::String (selStart_, 2) + "-" + juce::String (selEnd_, 2));

    if (state_ == State::loaded)
    {
        const auto band = actionRow().withBottom (statusRow().getBottom() - 6);
        if (band.contains (e.getPosition()))
        {
            const int i = juce::jlimit (0, 3, (e.getPosition().x - band.getX()) * 4 / band.getWidth());
            juce::TextButton* actions[] = { &cut_, &pauses_, &grid_, &manual_ };
            if (actions[i]->isEnabled()) actions[i]->onClick();
            return;
        }
    }
    if (state_ == State::empty)
    {
        if (dropArea().toFloat().contains (e.position))
            openChooser();

        return;
    }

    if (state_ == State::done && kind_ == Kind::kit && overWave (e.position) && ! e.mods.isShiftDown())
    {
        focusDraft();
        const int at = juce::roundToInt ((xToSeconds (e.position.x) - kitStart_) * kit_.rate);
        if (editable() && (at < 0 || at >= sourceEnd_)) return;
        stopAudition();
        if (editable() && e.getNumberOfClicks() == 2)
        {
            addCut (at);
            return;
        }
        if (editable())
        {
            float best = 7.0f;
            for (int i = 1; i < kitPieces_; ++i)
            {
                const float distance = std::abs (e.position.x - secondsToX (
                    kitStart_ + (double) kit_.starts[(size_t) i] / kit_.rate));
                if (distance < best) { best = distance; moving_ = i; }
            }
            if (moving_ >= 0)
            {
                dragAt_ = kit_.starts[(size_t) moving_];
                lastScrub_ = 0;
                auditionSlice (moving_);
                return;
            }
        }
        for (size_t i = 0; i < kit_.clips.size(); ++i)
            if (at >= kit_.starts[i] && at < kit_.starts[i] + kit_.clips[i].getNumSamples())
            {
                auditionSlice ((int) i);
                break;
            }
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
        discardDraft();
        grab_ = Grab::create;
        selStart_ = selEnd_ = dragAnchor_;
        clampSelection();
        repaint();
    }
}

void TranscribePage::mouseDrag (const juce::MouseEvent& e)
{
    if (moving_ > 0 && editable())
    {
        const int low = kit_.starts[(size_t) moving_ - 1] + minSpan();
        const int high = endOf (moving_) - minSpan();
        if (low > high) return;
        dragAt_ = juce::jlimit (low, high, juce::roundToInt ((xToSeconds (e.position.x) - kitStart_) * kit_.rate));
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - lastScrub_ >= 65)
        {
            lastScrub_ = now;
            auto& raw = kit_.sourceAudio;
            juce::AudioBuffer<float> head (raw.getArrayOfWritePointers(), juce::jmin (2, raw.getNumChannels()),
                dragAt_, juce::jmin (kit_.rate / 5, endOf (moving_) - dragAt_));
            clipPreview_ = proc_.startWavePreview (head, kit_.rate);
        }
        repaint();
        return;
    }
    if (grab_ == Grab::none)
        return;

    if (! dragMoved_ && std::abs (e.position.x - dragAnchorX_) > kMoveSlop)
    {
        cutWholeFile_ = false;
        discardDraft();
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
        discardDraft();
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
    if (moving_ > 0 && editable())
    {
        const int index = moving_;
        moving_ = -1;
        if (dragAt_ != kit_.starts[(size_t) index])
        {
            remember();
            kit_.starts[(size_t) index] = dragAt_;
            rebuildDraft (undo_.back().points);
            auditionSlice (index);
            return;
        }
    }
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

    if (! over && state_ == State::loaded
        && actionRow().withBottom (statusRow().getBottom() - 6).contains (e.getPosition()))
    {
        hoverZone_ = 0;
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        return;
    }
    if (over && editable() && ! e.mods.isShiftDown())
    {
        hoverZone_ = 0;
        for (int i = 1; i < kitPieces_; ++i)
            if (std::abs (e.position.x - secondsToX (kitStart_ + (double) kit_.starts[(size_t) i] / kit_.rate)) < 7.0f)
            {
                setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
                return;
            }
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        return;
    }
    if (state_ == State::empty || ! over)
    {
        if (hoverZone_ != 0)
        {
            hoverZone_ = 0;
            repaint (waveArea());
        }
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    const float x = e.position.x;
    const bool nearLeft  = std::abs (x - secondsToX (selStart_)) <= kHandleGrab;
    const bool nearRight = std::abs (x - secondsToX (selEnd_)) <= kHandleGrab;
    const bool nearEdge  = nearLeft || nearRight;

    const bool inside = x > secondsToX (selStart_) && x < secondsToX (selEnd_);

    //  The drag promise now has a drawing as well as a cursor: the edge under
    //  the pointer turns accent with a wider grip, and the selection washes a
    //  step deeper while the pointer is inside it (see paintWave). Before this
    //  the three cursors were the only thing that changed.
    const int zone = nearLeft ? 1 : nearRight ? 2 : inside ? 3 : 0;
    if (zone != hoverZone_)
    {
        hoverZone_ = zone;
        repaint (waveArea());
    }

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
    if (hoverZone_ != 0)
    {
        hoverZone_ = 0;
        repaint (waveArea());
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
    g.fillAll (kBackground);
    paintHeader (g);

    if (state_ == State::empty)
    {
        paintDropArea (g);

        if (message_.isNotEmpty())
        {
            g.setColour (kDanger);
            g.setFont (osui::labelFont (12.0f));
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
    paintStatus (g);
}

void TranscribePage::paintHeader (juce::Graphics& g)
{
    auto r = headerRow();
    g.setColour (kHeadingText);
    g.setFont (osui::labelFont (r.getWidth() < 830 ? 15.0f : 18.0f));
   #if JUCE_LINUX
    g.drawFittedText (state_ == State::empty ? "Slice audio and export MIDI   /   Melody detection needs ONNX"
                                           : "Slice audio",
                      r, juce::Justification::centredLeft, 1);
   #else
    g.drawText (state_ == State::empty ? "Audio to slices or MIDI" : "Slice audio",
                r, juce::Justification::centredLeft);
   #endif
    if (state_ == State::empty) return;
    if (editable())
    {
        const auto* chosen = method_ == Method::manual ? &manual_ : method_ == Method::grid ? &grid_
                           : method_ == Method::pauses ? &pauses_ : &cut_;
        g.setColour (kAccentFilter.base);
        g.fillRoundedRectangle (chosen->getBounds().withY (r.getBottom()).withHeight (3).reduced (7, 0).toFloat(), 1.5f);
    }
    else if (state_ == State::loaded)
    {
        const char* titles[] = { "Transients", "Phrases", "Grid", "Manual" };
        const char* tips[] = { "Rhythms and plucks", "Voices with pauses", "Pads and loops", "Tap T while looping" };
        auto band = actionRow().withBottom (statusRow().getBottom() - 6);
        for (int i = 0; i < 4; ++i)
        {
            auto item = band.removeFromLeft (band.getWidth() / (4 - i)).reduced (3, 2);
            g.setColour (kHeadingText.withAlpha (0.05f));
            g.fillRoundedRectangle (item.toFloat(), 6);
            g.setColour (kHeadingText);
            g.setFont (osui::labelFont (16.0f));
            g.drawText (titles[i], item.removeFromTop (item.getHeight() / 2), juce::Justification::centred);
            g.setFont (osui::labelFont (14.0f));
            g.setColour (kBodyText);
            g.drawText (tips[i], item, juce::Justification::centred);
        }
    }
    else if (state_ == State::failed)
    {
        g.setColour (kBodyText);
        g.setFont (osui::labelFont (14.0f));
        g.drawFittedText ("Transients for attacks      Phrases for pauses      Grid for equal slices      Manual to tap along",
                          actionRow(), juce::Justification::centred, 1);
    }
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
    g.setFont (osui::labelFont (19.0f));
    g.drawText (message_.isEmpty() ? juce::String ("Drop audio or click to browse") : message_,
                r.withY (midY - 20.0f).withHeight (20.0f),
                juce::Justification::centred);

    g.setColour (kOffText);
    g.setFont (osui::labelFont (11.0f));
    g.setFont (osui::labelFont (14.0f));
    g.drawText ("Vocals, instruments, loops or field recordings", r.withY (midY + 6.0f).withHeight (20.0f),
                juce::Justification::centred);
}

void TranscribePage::paintFileRow (juce::Graphics& g)
{
    auto r = fileRow();

    g.setColour (kHeadingText);
    g.setFont (osui::labelFont (13.0f));
    r.removeFromRight (scopeWholeAvailable() ? 335 : 160);
    g.drawText (file_.getFileName(), r.withTrimmedRight (145),
                juce::Justification::centredLeft, true);

    //  Rate and length. "0:09" used to lead this line and was the same duration
    //  as the "8.73 s" that ends it, rounded the other way - one number measured
    //  twice reads as two facts until you check.
    const juce::String info = juce::String (rate_ / 1000.0, 1) + " kHz   "
                            + juce::String (seconds_, 2) + " s";

    g.setColour (kOffText);
    g.setFont (osui::labelFont (11.0f));
    g.drawText (info, r, juce::Justification::centredRight);
}

void TranscribePage::paintWave (juce::Graphics& g)
{
    auto r = waveArea().toFloat();

    if (r.getWidth() <= 0.0f || r.getHeight() <= 0.0f)
        return;

    g.setColour (kPlotBg);
    g.fillRoundedRectangle (r, 4.0f);

    const float mid = r.getCentreY();

    const bool all = cutWholeFile_ && scopeWholeAvailable();
    const float x0 = secondsToX (all ? 0.0 : selStart_);
    const float x1 = secondsToX (all ? seconds_ : selEnd_);

    auto sel = juce::Rectangle<float>::leftTopRightBottom (x0, r.getY(),
                                                           juce::jmax (x0 + 1.0f, x1), r.getBottom())
                   .getIntersection (r);

    if (! sel.isEmpty())
    {
        g.setColour (kHeadingText.withAlpha (hoverZone_ == 3 ? 0.11f : 0.06f));
        g.fillRect (sel);
    }

    const int w = (int) r.getWidth();

    if (w > 0 && ! peaksLo_.empty())
    {
        const int buckets = (int) peaksLo_.size();
        const float half = juce::jmax (12.0f, r.getHeight() * 0.5f - 23.0f);

        g.setColour (kBodyText.withAlpha (0.78f));

        for (int x = 0; x < w; ++x)
        {
            const auto first = (int) ((juce::int64) x * buckets / w);
            const auto last = juce::jmax (first + 1, (int) ((juce::int64) (x + 1) * buckets / w));
            const float top = mid - *std::max_element (peaksHi_.begin() + first, peaksHi_.begin() + last) * half;
            const float bot = mid - *std::min_element (peaksLo_.begin() + first, peaksLo_.begin() + last) * half;

            g.drawVerticalLine ((int) (r.getX() + (float) x),
                                juce::jmin (top, bot),
                                juce::jmax (top, bot) + 1.0f);
        }
    }

    g.setColour (kBorder.withAlpha (0.3f));
    g.drawHorizontalLine ((int) mid, r.getX(), r.getRight());

    if (! sel.isEmpty())
    {
        const bool leftHot  = hoverZone_ == 1;
        const bool rightHot = hoverZone_ == 2;
        const float edgeW   = 2.0f;
        const auto hot      = juce::Colour (kAccentFilter.base);

        g.setColour (leftHot ? hot : juce::Colour (kHeadingText).withAlpha (0.8f));
        g.fillRect (juce::Rectangle<float> (sel.getX(), r.getY(), edgeW, r.getHeight()));
        g.setColour (rightHot ? hot : juce::Colour (kHeadingText).withAlpha (0.8f));
        g.fillRect (juce::Rectangle<float> (sel.getRight() - edgeW, r.getY(), edgeW, r.getHeight()));

        //  The grips, so the edges look draggable rather than merely coloured.
        //  The one under the pointer widens and takes the accent, so the side
        //  the resize arrow is promising is the side that lights.
        const float gripH = juce::jmin (18.0f, r.getHeight() * 0.3f);
        const float gripW = leftHot || rightHot ? 6.0f : 4.0f;

        g.setColour (leftHot ? hot : juce::Colour (kHeadingText));
        g.fillRect (juce::Rectangle<float> (sel.getX() - 1.0f, mid - gripH * 0.5f, gripW, gripH));
        g.setColour (rightHot ? hot : juce::Colour (kHeadingText));
        g.fillRect (juce::Rectangle<float> (sel.getRight() - gripW + 1.0f, mid - gripH * 0.5f, gripW, gripH));
    }

    if (state_ == State::done && kind_ == Kind::kit && kit_.rate > 0)
    {
        const auto pos = [this] (int i)
        {
            const int at = i == moving_ ? dragAt_ : kit_.starts[(size_t) i];
            return juce::roundToInt (secondsToX (kitStart_ + (double) at / kit_.rate));
        };
        for (int i = 0; i < (int) kit_.starts.size(); ++i)
        {
            const int x = pos (i);
            const int right = i + 1 < kitPieces_ && ! cutOnePerSound_ ? pos (i + 1)
                : juce::roundToInt (secondsToX (kitStart_ + (double) (kit_.starts[(size_t) i]
                                        + kit_.clips[(size_t) i].getNumSamples()) / kit_.rate));
            const bool chosen = i == selected_;
            const auto ink = chosen ? juce::Colour (kAccentFilter.base) : juce::Colour (kHeadingText);
            if (chosen)
            {
                g.setColour (ink.withAlpha (0.16f));
                g.fillRect (x, (int) r.getY(), right - x, (int) r.getHeight());
            }
            g.setColour (ink);
            g.fillRect (x, (int) r.getY(), chosen ? 3 : 1, (int) r.getHeight() - (r.getHeight() > 100 ? 20 : 0));
            if (right - x > 16)
            {
                g.setFont (osui::labelFont (14.0f));
                const auto name = i >= bank_ && i < bank_ + 9 && editable() ? juce::String ("ASDFGHJKL").substring (i - bank_, i - bank_ + 1)
                                                      : juce::String (i + 1);
                g.setColour (kHeadingText);
                g.drawText (name, x + 5, (int) r.getY() + 3, right - x - 6, 20, juce::Justification::centredLeft);
            }
        }
        if (looping_ && proc_.ownsWavePreview (clipPreview_))
        {
            const auto phase = proc_.samplePreviewPhase();
            if (phase >= 0)
            {
                g.setColour (kHeadingText);
                g.fillRect (juce::Rectangle<float> (secondsToX (kitStart_ + phase * sourceEnd_ / kit_.rate),
                                                    r.getY(), 2, r.getHeight()));
            }
        }
    }
    if (r.getHeight() > 100 && seconds_ > 0)
    {
        const double rough = seconds_ * 84 / r.getWidth();
        const double unit = std::pow (10.0, std::floor (std::log10 (rough)));
        const double step = unit * (rough <= unit ? 1 : rough <= 2 * unit ? 2 : rough <= 5 * unit ? 5 : 10);
        g.setFont (osui::labelFont (12.5f));
        for (int i = 0; i * step < seconds_; ++i)
        {
            const auto x = secondsToX (i * step);
            if (x + 52 >= r.getRight()) break;
            g.setColour (kBodyText.withAlpha (0.65f));
            g.fillRect (juce::Rectangle<float> (x, r.getBottom() - 9, 1, 9));
            g.setColour (kBodyText);
            g.drawText (juce::String (i * step, step < 0.01 ? 3 : step < 0.1 ? 2 : step < 1 ? 1 : 0) + " s",
                        (int) x + 5, (int) r.getBottom() - 20, 60, 18, juce::Justification::centredLeft);
        }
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
    g.setFont (osui::labelFont (14.0f));

    const juce::String text = cutWholeFile_ && scopeWholeAvailable() ? "Whole file" : "Selection  " + juce::String (selStart_, 2)
                            + " - " + juce::String (selEnd_, 2) + " s   ("
                            + juce::String (selEnd_ - selStart_, 2) + " s)";

    if (editable())
    {
        const int at = moving_ > 0 ? dragAt_ : kit_.starts[(size_t) selected_];
        g.setFont (osui::labelFont (14.0f));
        g.drawFittedText (hint_.isNotEmpty() ? hint_ :
            "Slice " + juce::String (selected_ + 1) + "    Start +" + juce::String (1000.0 * at / kit_.rate, 1)
              + " ms    Length " + juce::String (1000.0 * (endOf (selected_) - at) / kit_.rate, 1)
              + " ms     " + juce::String (midiBpm_, 1) + " BPM",
            r.withTrimmedRight (348), juce::Justification::centredLeft, 1);
        return;
    }
    g.drawText (hint_.isNotEmpty() ? hint_ : text, state_ == State::loaded ? r.withTrimmedRight (158) : r, juce::Justification::centredLeft);

    //  No "hold the selection to hear it": pressing a waveform to audition it is
    //  a gesture people bring with them, and on this page it was the third line
    //  explaining something the picture already shows. What stays is the answer
    //  a press needs - audio alone is not proof that the press landed.
    if (auditioning_)
    {
        g.setColour (kOffText.withAlpha (0.85f));
        g.setFont (osui::labelFont (11.0f));
        g.drawText ("playing the selection", r.withTrimmedRight (160), juce::Justification::centredRight);
    }
}

void TranscribePage::paintStatus (juce::Graphics& g)
{
    auto r = statusRow();

    if (r.getHeight() <= 2)
        return;

    if (state_ == State::running)
    {
        const double elapsed = juce::Time::getMillisecondCounterHiRes() - jobStartedAt_;

        //  One verb per exit. "Analysing" over a cut would describe a model that
        //  is not running, and the two take visibly different amounts of time -
        //  a cut over a whole file is the only thing on this page that is slow
        //  enough for the word to matter.
        g.setColour (kBodyText);
        g.setFont (osui::labelFont (13.0f));
        g.drawText ((kind_ == Kind::kit ? "Cutting " : "Analysing ")
                        + juce::String (elapsed / 1000.0, 2) + " s",
                    r.removeFromTop (20), juce::Justification::centredLeft);

        //  An indeterminate bar: the model decodes in windows and the detector
        //  reports nothing until it has finished, so a percentage here would be
        //  invented. What is honest is that something is happening.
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

    //  The two exits share this row and never its words. "35 hits C1-A#3" read
    //  as a transcription would be a lie about what is on the roll, and
    //  "35 notes" read as a kit would be a lie about what the keyboard holds.
    if (kind_ == Kind::kit)
    {
        if (state_ == State::done)
        {
            //  The numbers, then the way out. The hand-over button shares this
            //  line, so the text stops short of it rather than running under it.
            g.setColour (kHeadingText);
            g.setFont (osui::labelFont (14.0f));

            //  "Sounds" when the grouping ran, "hits" when every key is a hit:
            //  the number is the keyboard either way, and the noun is what makes
            //  it readable without counting keys.
            const juce::String noun = kitSounds_ > 0 ? "sound" : "slice";

            g.drawFittedText (juce::String (kitPieces_) + " " + noun + (kitPieces_ == 1 ? "" : "s") + "   "
                            + keyName (kitFirstKey_) + "-" + keyName (kitLastKey_)
                            + "    MIDI " + juce::String (kitFirstKey_) + "-" + juce::String (kitLastKey_)
                            + (editable() ? "     " + juce::String (sourceEnd_ / (double) kit_.rate, 2) + " s" : ""),
                        r.removeFromTop (20).withTrimmedRight (kOpenKitW + 118 + (applied_ ? 0 : kLayersW + kKitBtnGap)),
                        juce::Justification::centredLeft, 1);

            //  The second line is only for what the first one does not already
            //  say. "Replaced 23 zones on SAMPLE" used to open it on every
            //  successful cut: 23 is the first number on the line above, and the
            //  zone table is where you go to see them. Saying "I did the thing
            //  you asked for" costs a line and answers nothing.
            //
            //  Two things are worth the line: a forced kit, which otherwise
            //  reads exactly like a normal one (these are 64 windows of a
            //  continuous sound, not 64 of its 280 hits), and hits that fell
            //  past the last key, which are silently missing from the kit.
            juce::String dim = applied_ ? "Mapped. Keys outside this range do not trigger slices." : "Draft    Double-click to split    Drag a cut to listen    Shift-drag to reselect";
            dim << "   ";

            //  Where the keys came from, when that is not the same number as the
            //  keys themselves: "9 sounds" over "12 hits" is the grouping doing
            //  its job, and "24 hits" over "35 hits" is eleven hits that arrived
            //  too soon to be keys of their own. Said once, in the order it
            //  happened.
            if (method_ == Method::attacks && kitOnsets_ > 0 && (kitSounds_ > 0 || kitFolded_ > 0))
            {
                dim << "from " << juce::String (kitOnsets_)
                    << (kitOnsets_ == 1 ? " hit" : " hits");

                if (kitFolded_ > 0)
                    dim << ", " << juce::String (kitFolded_) << " too close to split";
            }

            if (method_ == Method::attacks && kitForced_ && kitOnsets_ > 0)
            {
                if (dim.isNotEmpty())
                    dim << "   -   ";

                dim << "cut anyway: " << juce::String (kitPieces_)
                    << " of " << juce::String (kitOnsets_) << " cuts";
            }

            if (kitDropped_ > 0 && (cutOnePerSound_ || sourceEnd_ < kit_.sourceAudio.getNumSamples()))
            {
                if (dim.isNotEmpty())
                    dim << "   -   ";

                dim << juce::String (kitDropped_)
                    << (kitDropped_ == 1 ? " hit" : " hits") << " fell past the last key";
            }

            //  Where the cut landed, on the same band as the three buttons that
            //  cut again, and stopping short of them. The zone table already
            //  carries the file's name, so repeating it here would be the third
            //  place the same eight characters appear.
            if (! cutOnePerSound_ && midi_.count == 0)
                dim = "Outside ROLL timing limits. Adjust the selection.";
            if (kitDropped_ > 0 && (cutOnePerSound_ || sourceEnd_ < kit_.sourceAudio.getNumSamples()))
                dim = "Key limit: " + juce::String (kitDropped_) + " hits omitted. Shorten selection.";
            if (kitNotice_.isNotEmpty()) dim = kitNotice_;
            if (dim.isNotEmpty())
            {
                g.setColour (kitNotice_.isNotEmpty() ? kDanger : kOffText.withAlpha (0.85f));
                g.setFont (osui::labelFont (13.0f));
                g.drawFittedText (dim, r.withTrimmedTop (2).withTrimmedRight ((moreHits_.isVisible() ? kKitKnobsW : kBaseKeyW) + 10),
                                  juce::Justification::centredLeft, 1);
            }

            return;
        }

        if (state_ == State::failed)
        {
            g.setColour (kDanger);
            g.setFont (osui::labelFont (12.0f));
            g.drawFittedText (message_, r.removeFromTop (26), juce::Justification::topLeft, 2);

            //  The evidence, or the reassurance - whichever this refusal has.
            //  The headline above is the sentence that has to be read; this one
            //  is the number under it, and finishCut decides which it is.
            //
            //  Stops short of the offer on the same band: the count in "280 cuts
            //  in 25.6 s" is what the offer's 64 is being measured against, so
            //  the two have to be readable together.
            g.setColour (kOffText.withAlpha (0.85f));
            g.setFont (osui::labelFont (11.0f));

            auto evidence = r.removeFromTop (16);

            if (kitForcePieces_ > 0)
                evidence.removeFromRight (kCutAnywayW + 10);

            g.drawFittedText (kitDetail_.isNotEmpty() ? kitDetail_
                                                      : juce::String ("the zone table was not touched"),
                              evidence, juce::Justification::centredLeft, 1);

            return;
        }

        return;
    }

    if (state_ == State::done)
    {
        g.setColour (kHeadingText);
        g.setFont (osui::labelFont (14.0f));
        g.drawText (juce::String (notesPlaced_) + " notes   " + rangeText_
                        + "   " + juce::String (juce::roundToInt (elapsedMs_)) + " ms",
                    r.removeFromTop (20), juce::Justification::centredLeft);

        if (notesDropped_ > 0)
        {
            g.setColour (kMinor);
            g.setFont (osui::labelFont (11.0f));
            g.drawText (juce::String (notesDropped_)
                            + " note(s) fell past the end of the roll and were dropped",
                        r.removeFromTop (16), juce::Justification::centredLeft);
        }

        g.setColour (kOffText.withAlpha (0.8f));
        g.setFont (osui::labelFont (11.0f));
        g.drawText ("Draft ready. MIDI... to save or send to empty PROJECT",
                    r.removeFromTop (16), juce::Justification::centredLeft);

        return;
    }

    if (state_ == State::failed)
    {
        g.setColour (kDanger);
        g.setFont (osui::labelFont (12.0f));
        g.drawFittedText (message_, r.removeFromTop (34), juce::Justification::topLeft, 2);
    }
}

} // namespace osui
