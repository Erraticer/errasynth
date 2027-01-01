#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "NotePattern.h"
#include "../ExportFile.h"
#include "PluginProcessor.h"
#include "Transcribe/TranscribeEngine.h"

// ============================================================================
//  TRANSCRIBE — a recording goes in, notes come out.
//
//  It replaced MATCH, which turned a recording into a *patch*: one period cut
//  out of the file and installed as oscillator 0's wavetable, plus an ADSR
//  guessed from a loudness curve. Aligning a weak model perfectly still gives a
//  weak sound, so the feature is gone (tag `match-final-20261024`) and what
//  stands here produces the thing a recording actually contains: note events.
//
//  The one interaction, and why it is shaped this way
//  --------------------------------------------------
//  A file comes in two ways — dropped on the page, or picked through the
//  chooser — and both land in the same place: a waveform with a selection on
//  it. The selection is the whole point. The model reads one roll's worth at
//  a time because that is what the roll holds, and on a full mix it hears the bass
//  line rather than the melody unless the user frames the part they meant. So
//  the page does not guess: it shows the file, defaults to the whole roll,
//  and lets the selection be dragged to whatever part the user is actually
//  after. What is transcribed is what is highlighted.
//
//  Holding the selection plays it. Not a note — the PCM goes straight into the
//  output through the SAMPLE page's preview player, so the patch's envelope,
//  filters and master level are all out of the path and the user hears the
//  file rather than their instrument. That is the only way to answer "is this
//  the part I want" before spending a transcription on it.
//
//  Melody analysis and audio slicing create separate drafts. Transients,
//  quiet gaps, equal divisions and hand placement preserve timeline order.
//  Group sounds collects representatives and has no trigger sequence.
//  Only an explicitly chosen empty destination accepts a draft.
//
//  Acceptance criteria and the numbers behind them: _notes/docs/HANDOFF_TRANSCRIBE.md.
// ============================================================================

namespace osui
{

class TranscribePage : public juce::Component,
                       public juce::FileDragAndDropTarget,
                       private juce::Timer
{
public:
    explicit TranscribePage (ErraSynthAudioProcessor& p);
    ~TranscribePage() override;

    /** The editor's timer. Nothing here polls the engine — a transcription
        reports back through callAsync — so this only keeps the elapsed readout
        honest while a job is running. */
    void syncFromEngine();

    /** Loads a file as if it had been dropped on the page.

        Public because the control port's `page file=` uses it. Injected clicks
        do not reach this editor (ControlServer_Page.cpp measured it), so there
        is no other way for a check to photograph the loaded state - and a page
        that can only be tested by hand does not get tested. */
    bool loadFile (const juce::File&);

    /** Fired when the user asks to open the kit that the last cut built, and
        never on a refusal or straight after a cut. A refusal is a sentence about
        *this* selection and it belongs on this page; a kit is played on SAMPLE,
        so the editor is told and it moves the user there. Kept as a callback
        because the page does not own the tab strip - the editor is the only
        object that knows what a page change is. */
    std::function<void()> onKitReady;

    bool keyPressed (const juce::KeyPress&) override;
    void visibilityChanged() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    void mouseMove  (const juce::MouseEvent&) override;
    void mouseExit  (const juce::MouseEvent&) override;
    void mouseDown  (const juce::MouseEvent&) override;
    void mouseDrag  (const juce::MouseEvent&) override;
    void mouseUp    (const juce::MouseEvent&) override;

    //  The JUCE build in this tree predates FileDragAndDropTarget::SourceDetails:
    //  the file-drop interface here is the StringArray one, which is why these
    //  four names differ from the DragAndDropTarget family used elsewhere.
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit  (const juce::StringArray&) override;
    void filesDropped  (const juce::StringArray&, int, int) override;

private:
    // ---- state --------------------------------------------------------------
    enum class State { empty, loaded, running, done, failed };

    //  Which of the two exits produced the state above. `done` is a note count
    //  for one and a hit count for the other, and "35 hits G#1-D4" reading as a
    //  transcription would be a lie about what is now on the roll.
    enum class Kind { roll, kit };

    //  What the press that is currently down is doing. A press inside the
    //  selection starts an audition and only becomes a move once it has
    //  travelled past kMoveSlop — so the two gestures can share the same
    //  pixels without either of them needing a modifier key. A selection that
    //  already covers the whole file has nowhere to move to, so the same drag
    //  turns into a create instead of quietly doing nothing.
    enum class Grab { none, create, leftEdge, rightEdge, move };

    static constexpr float kHandleGrab = 6.0f;   // px either side of an edge
    static constexpr float kMoveSlop   = 4.0f;   // px before an audition becomes a move
    static constexpr int   kPeaks      = 2048;   // waveform buckets, not frames
    static constexpr double kMinSelection = 0.05;

    class Job;

    // ---- file ---------------------------------------------------------------
    void openChooser();
    void clearFile();
    void finishPeaks();
    void resetSelection();

    // ---- audition -----------------------------------------------------------
    void startAudition();
    void stopAudition();

    // ---- transcription ------------------------------------------------------
    void beginTranscribe();
    void finishJob (const ostr::EngineResult&, std::vector<errasynth::Note>);

    // ---- cutting ------------------------------------------------------------
    //  Two calls, not one, and the split is about the frame the user sees
    //  rather than about threads. beginCut() switches the page into `running`
    //  and schedules runCut() one message-loop turn later, so the row says
    //  "Cutting" before the work starts. With the selection as the material that
    //  is ~40 ms and the split is pure courtesy; with the whole file it is
    //  measured at 430 ms for the longest material the core accepts, and half a
    //  second of a page that has not acknowledged the press reads as a dead
    //  button. Same thread either way - the cut publishes a bank the audio
    //  thread reads and then switches controls on, and those setters are
    //  message-thread APIs. See _notes/docs/SLICE_TO_KIT.md.
    //  `force` is the second press of the second exit: cut material the detector
    //  called continuous anyway. It describes *this* press and is not stored,
    //  because the guard is right about most material - a sticky flag would
    //  quietly turn every later re-cut into a forced one.
    void beginCut (bool force);
    void runCut (bool force);   // the blocking part, one turn after beginCut
    void finishCut (const ErraSynthAudioProcessor::SliceKitReport&);

    /** Cuts again with the last span, nudging one knob. The kit is published
        and the row redrawn in place, so this is the whole of "that was close,
        try harder" - no dialog, no undo, no second file. */
    void recut (int firstKeyShift, float sensitivityShift);

    /** The result row's two "give me more/less" buttons, whose meaning depends on
        what one key holds: sensitivity while every key is a hit, the merge
        distance while every key is a sound. */
    void nudge (bool more);

    /** Which span the current scope chip selects. */
    bool   scopeWholeAvailable() const;

    // ---- layout -------------------------------------------------------------
    juce::Rectangle<int> content() const;
    juce::Rectangle<int> headerRow() const;
    juce::Rectangle<int> dropArea() const;
    juce::Rectangle<int> fileRow() const;
    juce::Rectangle<int> waveArea() const;
    juce::Rectangle<int> belowStack() const;   // the three rows under the wave
    juce::Rectangle<int> selectionRow() const;
    juce::Rectangle<int> actionRow() const;
    juce::Rectangle<int> statusRow() const;

    // ---- geometry -----------------------------------------------------------
    double xToSeconds (float x) const;
    float  secondsToX (double s) const;
    double currentBpm() const;
    double barsSeconds() const;          // the span the roll can hold
    double maxSelectionSeconds() const;  // min(file, bars)
    void   clampSelection();
    bool   overWave (juce::Point<float>) const;

    // ---- paint helpers ------------------------------------------------------
    void paintHeader (juce::Graphics&);
    void paintDropArea (juce::Graphics&);
    void paintFileRow (juce::Graphics&);
    void paintWave (juce::Graphics&);
    void paintSelectionRow (juce::Graphics&);
    void paintStatus (juce::Graphics&);

    void dress (juce::TextButton&, bool on);

    //  ---- painted regions ---------------------------------------------------
    //
    //  Everything this page shows above the buttons is drawn by paint(): the
    //  drop box, the waveform, the file line, the selection line, the result
    //  line. A drawn block carries no colour record, so the skin designer's hit
    //  table found *zero* slots here - TRANSCRIBE was the one page that could
    //  not be recoloured at all, and a click anywhere on it answered `pageBg`.
    //
    //  These zones are that record. One empty component per drawn block, sized
    //  to it in resized(), naming the slots the block paints in the order it
    //  paints them - the first is the fill, which is what a click picks, and the
    //  rest become chips beside it.
    //
    //  No paint and no press: the page owns the drag, the audition and the file
    //  drop, so a zone that took the mouse would break the waveform it describes.
    struct Zone : juce::Component
    {
        Zone (std::initializer_list<ostheme::ThemeColour> slots)
        {
            setInterceptsMouseClicks (false, false);

            int which = 0;
            for (const auto& s : slots)
                ostheme::skinSlot (*this, s, which++);
        }
    };

    void placeZones();

    //  juce::Timer::timerCallback is pure virtual, so this is not optional.
    void timerCallback() override;

    // ---- members ------------------------------------------------------------
    ErraSynthAudioProcessor& proc_;

    std::unique_ptr<juce::FileChooser> chooser_;
    std::unique_ptr<Job> job_;
    ErraSynthAudioProcessor::KitDraft kit_;
    errasynth::NotePattern midi_;
    double kitStart_ = 0, midiBpm_ = 0;
    using KitTarget = ErraSynthAudioProcessor::KitTarget;
    class ReplacePrompt;
    std::unique_ptr<ReplacePrompt> replace_;
    KitTarget sentBank_;
    bool applied_ = false, slicesOnly_ = true;
    juce::String kitNotice_;
    juce::TextButton layers_;
    void requestKitTransfer();
    void applyKit (KitTarget, bool confirmed);
    void cancelReplace();
    void checkAppliedBank();
    juce::TextButton send_;
    void sendMidi();
    bool saveBundle (const juce::File&, errasynth::exportfile::Policy) const;
    std::uint64_t draftVersion_ = 0;
    std::uint64_t clipPreview_ = 0;
    void discardDraft();
    enum class Method { attacks, pauses, grid, manual };
    Method method_ = Method::attacks;
    int divisions_ = 8, bank_ = 0;
    struct CutEdit
    {
        std::vector<int> points;
        int selection, end, divisions;
        Method method;
    };
    struct Pad : juce::Button
    {
        Pad() : Button ("Slice") { setTriggeredOnMouseDown (true); setWantsKeyboardFocus (false); }
        int index = -1;
        bool active = false;
        void paintButton (juce::Graphics&, bool, bool) override;
    };
    Pad pads_[9];
    juce::TextButton pauses_ { "Phrases" }, grid_ { "Grid 8" }, minus_ { "-" }, plus_ { "+" },
                     back_ { "<" }, next_ { ">" };
    void layoutPads();
    void changeBank (int);
    bool confirmSwitch (const juce::String&);
    juce::String pending_;
    double confirmUntil_ = 0;
    void splitSelection (Method, int);
    static std::vector<int> phraseCuts (const juce::AudioBuffer<float>&, int);
    std::vector<CutEdit> undo_;
    int sourceEnd_ = 0, selected_ = 0, moving_ = -1, dragAt_ = 0;
    double lastScrub_ = 0;
    bool looping_ = false;
    juce::String hint_;
    juce::TextButton loop_ { "Loop" }, manual_ { "Manual" }, undoCut_ { "Undo cut" },
                     deleteCut_ { "Delete" }, tap_ { "Tap  T" };
    bool editable() const;
    int endOf (int) const;
    int minSpan() const;
    void focusDraft();
    void manualDraft();
    void refreshSequence();
    void rebuildDraft (const std::vector<int>& previous = {});
    void remember();
    void undoCut();
    void eraseCut();
    void addCut (int);
    void auditionSlice (int);
    void toggleLoop();
    void tapCut();

    juce::TextButton choose_, clear_, transcribe_, cut_;

    //  The two scope chips, the two hit-count knobs, the base key and the
    //  hand-over. All of them appear only when they can do something: the chips
    //  only on material longer than the roll can hold, the three knobs only
    //  after a cut has landed, the hand-over only when there is a kit to open.
    juce::TextButton scopeSel_, scopeAll_, moreHits_, fewerHits_, baseKey_, openKit_;
    juce::TextButton perSound_;

    //  And the one button that appears on a refusal instead of on a result:
    //  "cut anyway (64)", offered only when the refusal was the density guard -
    //  the other refusals (no transients at all, every piece too short) are not
    //  opinions that a second press could overrule.
    juce::TextButton cutAnyway_;

    //  The colour records for the drawn blocks above. Declared here rather than
    //  in ErraSynthEditor because the geometry is this page's own - see Zone.
    Zone headerZone_ { kHeadingText, kBorder };
    Zone fileZone_   { kHeadingText, kOffText };
    Zone dropZone_   { kPlotBg, kCardBg, kBorder, kBodyText };
    Zone waveZone_   { kPlotBg, kBodyText, kHeadingText, kAccentFilter.base };
    Zone selZone_    { kBodyText, kOffText };
    Zone statusZone_ { kHeadingText, kOffText, kDanger, kMinor };

    juce::File file_;
    std::vector<float> pcm_;          // mono, at the file's own rate
    std::vector<float> peaksLo_, peaksHi_;
    double rate_ = 44100.0;
    double seconds_ = 0.0;

    double selStart_ = 0.0;
    double selEnd_ = 0.0;

    //  Drag bookkeeping: the selection as it stood when the press landed, so a
    //  move applies a delta to a fixed origin instead of accumulating.
    double dragSelStart_ = 0.0;
    double dragSelEnd_ = 0.0;
    double dragAnchor_ = 0.0;
    float  dragAnchorX_ = 0.0f;
    bool   dragMoved_ = false;

    Grab   grab_ = Grab::none;
    bool   auditioning_ = false;
    bool   dragOver_ = false;
    bool   hovering_ = false;
    //  Which gesture the wave area is advertising under the pointer: 0 none,
    //  1 left edge, 2 right edge, 3 inside the selection. Cursor and highlight
    //  are read from this one answer, so the edge that lights is the edge the
    //  arrow promises (UX-003).
    int    hoverZone_ = 0;

    State  state_ = State::empty;
    Kind   kind_  = Kind::roll;
    juce::String message_;

    int    notesPlaced_ = 0;
    int    notesDropped_ = 0;
    juce::String rangeText_;
    double elapsedMs_ = 0.0;
    double jobStartedAt_ = 0.0;

    //  The last cut, kept apart from the transcription's numbers so switching
    //  between the two exits never shows one exit's result under the other's
    //  words.
    int    kitPieces_ = 0;
    int    kitFirstKey_ = 0;
    int    kitLastKey_ = 0;
    int    kitDropped_ = 0;      //  hits past the last key the kit was given
    int    kitSounds_ = 0;       //  distinct sounds the grouping found (0 = one key per hit)
    int    kitFolded_ = 0;       //  hits kept with the hit before them, too close to split
    double kitMs_ = 0.0;
    juce::String kitDetail_;     //  the detector's own sentence, on a refusal

    //  A refusal's offer, in two numbers: how many keys the forced cut would
    //  fill (zero means this refusal is not the density guard, so there is no
    //  button) and how many cuts were found to spread them over.
    int    kitForcePieces_ = 0;
    int    kitOnsets_ = 0;
    bool   kitForced_ = false;   //  the kit on the table came through that offer

    //  The knobs the last cut used, kept so the row's three buttons can cut
    //  again from exactly the same material with one of them moved. Not reset by
    //  a re-cut - only by loading another file - because they describe the
    //  setting the user has arrived at, not this particular result.
    bool   cutWholeFile_   = false;
    int    cutFirstKey_    = 36;
    float  cutSensitivity_ = 0.4f;

    //  What one key holds, and - when it holds a sound - how far apart two hits
    //  may be and still count as the same instrument. The mode survives a file
    //  change (it is a way of working); the merge distance does not (it is a
    //  setting arrived at for one take, like sensitivity).
    bool   cutOnePerSound_ = false;
    float  cutMergeDb_     = 4.5f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TranscribePage)
};

} // namespace osui
